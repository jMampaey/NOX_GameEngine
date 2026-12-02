#include <doctest/doctest.h>
#include "upload_ring.hpp"

#include <cstdint>
#include <vector>

// ── Upload ring (roadmap: Lighting, step 1) ────────────────────────────────
// The renderer's per-frame constant allocator, without a GPU: a plain byte
// array stands in for the mapped UPLOAD buffer and a made-up, 256-aligned
// number for its GPU virtual address.

using nox::render::RingAllocation;
using nox::render::UploadRing;

namespace {
    constexpr uint64_t kGpuBase = 0x10000; // 64 KB aligned, like a real buffer

    struct Ring {
        std::vector<uint8_t> memory;
        UploadRing           ring;

        explicit Ring(const uint64_t capacity) : memory(capacity) {
            REQUIRE(ring.Attach(memory.data(), kGpuBase, capacity));
        }
    };
}

TEST_SUITE("UploadRing") {

    TEST_CASE("Every allocation starts on 256 bytes") {
        Ring r(4096);
        const RingAllocation a = r.ring.Allocate(144);
        const RingAllocation b = r.ring.Allocate(208);
        const RingAllocation c = r.ring.Allocate(1);
        REQUIRE(a.IsValid());
        REQUIRE(b.IsValid());
        REQUIRE(c.IsValid());

        CHECK(a.offset == 0);
        CHECK(b.offset == 256);
        CHECK(c.offset == 512);
        for (const RingAllocation& x : {a, b, c}) {
            CHECK(x.gpu % UploadRing::kConstantAlignment == 0);
            CHECK(x.offset % UploadRing::kConstantAlignment == 0);
        }
        CHECK(r.ring.Used() == 513);
    }

    TEST_CASE("CPU pointer and GPU address point at the same offset") {
        Ring r(4096);
        r.ring.Allocate(10);
        const RingAllocation a = r.ring.Allocate(64);
        REQUIRE(a.IsValid());
        CHECK(static_cast<uint8_t*>(a.cpu) == r.memory.data() + a.offset);
        CHECK(a.gpu == kGpuBase + a.offset);
        CHECK(a.size == 64);
    }

    TEST_CASE("Push copies the value") {
        struct Payload {
            float    values[4];
            uint32_t tint;
        };
        Ring           r(1024);
        const Payload  in = {{1.f, 2.f, 3.f, 4.f}, 0xFF00FF00u};
        const RingAllocation a = r.ring.Push(in);
        REQUIRE(a.IsValid());
        const auto* out = static_cast<const Payload*>(a.cpu);
        CHECK(out->values[0] == 1.f);
        CHECK(out->values[3] == 4.f);
        CHECK(out->tint == 0xFF00FF00u);
    }

    TEST_CASE("A smaller alignment packs tighter") {
        Ring r(1024);
        const RingAllocation a = r.ring.Allocate(12, 16);
        const RingAllocation b = r.ring.Allocate(12, 16);
        REQUIRE(a.IsValid());
        REQUIRE(b.IsValid());
        CHECK(a.offset == 0);
        CHECK(b.offset == 16);
    }

    TEST_CASE("Overflow fails, reserves nothing and is counted") {
        Ring r(1024); // four 256-byte slots
        for (int i = 0; i < 4; ++i) REQUIRE(r.ring.Allocate(200).IsValid());
        const uint64_t used = r.ring.Used();

        const RingAllocation full = r.ring.Allocate(16);
        CHECK_FALSE(full.IsValid());
        CHECK(full.gpu == 0);
        CHECK(r.ring.Used() == used);
        CHECK(r.ring.FailedCount() == 1);

        CHECK_FALSE(r.ring.Allocate(2048).IsValid()); // bigger than the whole buffer
        CHECK(r.ring.FailedCount() == 2);
    }

    TEST_CASE("An allocation that exactly fills the buffer succeeds") {
        Ring r(512);
        REQUIRE(r.ring.Allocate(256).IsValid());
        const RingAllocation last = r.ring.Allocate(256);
        REQUIRE(last.IsValid());
        CHECK(last.offset == 256);
        CHECK(r.ring.Used() == r.ring.Capacity());
        CHECK_FALSE(r.ring.Allocate(1).IsValid());
    }

    TEST_CASE("Reset frees everything and clears the failure count") {
        Ring r(512);
        r.ring.Allocate(512);
        CHECK_FALSE(r.ring.Allocate(1).IsValid());

        r.ring.Reset();
        CHECK(r.ring.Used() == 0);
        CHECK(r.ring.FailedCount() == 0);
        const RingAllocation a = r.ring.Allocate(100);
        REQUIRE(a.IsValid());
        CHECK(a.offset == 0); // reused from the start, like the next frame on that slot
    }

    TEST_CASE("Bad requests fail cleanly") {
        Ring r(1024);
        CHECK_FALSE(r.ring.Allocate(0).IsValid());
        CHECK_FALSE(r.ring.Allocate(16, 0).IsValid());
        CHECK_FALSE(r.ring.Allocate(16, 48).IsValid()); // not a power of two
        CHECK(r.ring.Used() == 0);
        CHECK(r.ring.FailedCount() == 3);
    }

    TEST_CASE("Attach rejects what the GPU would reject") {
        std::vector<uint8_t> memory(1024);
        UploadRing           ring;
        CHECK_FALSE(ring.Attach(nullptr, kGpuBase, 1024));
        CHECK_FALSE(ring.Attach(memory.data(), kGpuBase, 0));
        CHECK_FALSE(ring.Attach(memory.data(), kGpuBase + 64, 1024)); // misaligned GPU base
        CHECK_FALSE(ring.IsAttached());
        CHECK(ring.Attach(memory.data(), kGpuBase, 1024));
        CHECK(ring.IsAttached());
    }

    TEST_CASE("A detached ring hands out nothing") {
        UploadRing ring;
        CHECK_FALSE(ring.Allocate(16).IsValid());

        Ring r(1024);
        r.ring.Allocate(16);
        r.ring.Detach();
        CHECK_FALSE(r.ring.IsAttached());
        CHECK(r.ring.Used() == 0);
        CHECK_FALSE(r.ring.Allocate(16).IsValid());
    }

    TEST_CASE("Two frame slots are independent") {
        // The renderer's ring: one UploadRing per frame in flight. Resetting
        // the slot being recorded never touches the one the GPU may still read
        std::vector<uint8_t> memory(2 * 1024);
        UploadRing           frames[2];
        REQUIRE(frames[0].Attach(memory.data(), kGpuBase, 1024));
        REQUIRE(frames[1].Attach(memory.data() + 1024, kGpuBase + 1024, 1024));

        const RingAllocation inFlight = frames[0].Allocate(200);
        REQUIRE(inFlight.IsValid());
        frames[1].Allocate(200);

        frames[1].Reset(); // next frame starts on the other slot
        CHECK(frames[0].Used() == 200);
        const RingAllocation next = frames[1].Allocate(200);
        REQUIRE(next.IsValid());
        CHECK(next.gpu != inFlight.gpu);
        CHECK(next.gpu == kGpuBase + 1024);
    }
}