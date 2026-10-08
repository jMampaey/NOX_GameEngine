#include <doctest/doctest.h>
#include "event_bus.hpp"
#include "event_queue.hpp"
#include "asset_events.hpp"

#include <Windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

// A path-carrying payload that fills a whole queue slot. These tests used to
// borrow AssetUpdatedEvent, which no longer carries a path (Phase 13).
struct TestPathEvent {
    char path[EVENT_QUEUE_MAX_PAYLOAD];
};

// ── Hot-reload race regression test ────────────────────────────────────────
//
// Verifies the queue-and-drain threading contract introduced in F10:
//   - Producer thread calls EventQueue::Enqueue concurrently
//   - Main thread calls EventQueue::FlushTo concurrently
//   - No data corruption, no crash, no missed events beyond overflow drops
//
// Tests EventQueue<32> directly rather than AssetWatcher — the queue is the
// fix; the watcher is a thin wrapper around it. This keeps the test free of
// filesystem dependencies (no real .obj files needed).
//
// Three scenarios:
//   1. Single producer / main-thread drain — normal case
//   2. Burst producer — fills queue beyond capacity repeatedly, tests the
//      silent-drop overflow path under concurrent access
//   3. Payload integrity — verifies path strings survive concurrent memcpy

// ── Producer thread contexts ───────────────────────────────────────────────

struct ProducerCtx {
    EventQueue<32>* queue = nullptr;
    const char* path = nullptr;
    std::atomic<bool> stop = false;
    std::atomic<int> enqueued = 0;
};

static DWORD WINAPI SteadyProducer(void* param) {
    // Enqueues one event per iteration at full speed.
    auto* ctx = static_cast<ProducerCtx*>(param);
    while (!ctx->stop) {
        TestPathEvent e{};
        strncpy_s(e.path, sizeof(e.path), ctx->path, sizeof(e.path) - 1);
        ctx->queue->Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        ctx->enqueued.fetch_add(1, std::memory_order_relaxed);
        SwitchToThread();
    }
    return 0;
}

struct BurstCtx {
    EventQueue<32>* queue = nullptr;
    const char* path = nullptr;
    std::atomic<bool> stop = false;
};

static DWORD WINAPI BurstProducer(void* param) {
    // Enqueues 40 events per burst (capacity 32), so 8 are always dropped.
    const auto* ctx = static_cast<BurstCtx*>(param);
    while (!ctx->stop) {
        for (auto i = 0; i < 40; ++i) {
            TestPathEvent e{};
            strncpy_s(e.path, sizeof(e.path), ctx->path, sizeof(e.path) - 1);
            ctx->queue->Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        }
        SwitchToThread();
    }
    return 0;
}

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("Hot-reload race - EventQueue") {
    TEST_CASE("Single producer + main-thread drain runs without crash") {
        // Run for 200ms — enough for thousands of concurrent enqueue/drain cycles.
        static constexpr DWORD RUN_MS = 200;

        EventQueue<32> queue;
        EventBus bus;
        auto dispatched = 0;

        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void*, void* ud) { ++*static_cast<int*>(ud); }, &dispatched);

        ProducerCtx ctx;
        ctx.queue = &queue;
        ctx.path = "assets/cube.noxmesh";

        HANDLE thread = CreateThread(nullptr, 0, SteadyProducer, &ctx, 0, nullptr);
        REQUIRE(thread != nullptr);
        _Analysis_assume_(thread != nullptr); // REQUIRE throws; /analyze can't see that

        const ULONGLONG deadline = GetTickCount64() + RUN_MS;
        while (GetTickCount64() < deadline) {
            queue.FlushTo(&bus);
            SwitchToThread();
        }

        ctx.stop = true;
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        queue.FlushTo(&bus);

        CHECK(dispatched > 0);
        CHECK(queue.Count() == 0);

        printf("Hot-reload race (steady): enqueued=%d dispatched=%d dropped=%d\n", ctx.enqueued.load(), dispatched,
               ctx.enqueued.load() - dispatched);
    }

    TEST_CASE("Burst producer exceeds queue capacity repeatedly - no crash or corruption") {
        // Producer enqueues 40 events per burst (capacity 32, so 8 are always
        // dropped). Tests concurrent overflow — ring buffer state must stay valid.
        static constexpr auto BURST_ITERATIONS = 500;

        EventQueue<32> queue;
        EventBus bus;
        auto dispatched = 0;

        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void*, void* ud) { ++*static_cast<int*>(ud); }, &dispatched);

        BurstCtx ctx;
        ctx.queue = &queue;
        ctx.path = "assets/burst.noxmesh";

        HANDLE thread = CreateThread(nullptr, 0, BurstProducer, &ctx, 0, nullptr);
        REQUIRE(thread != nullptr);
        _Analysis_assume_(thread != nullptr); // REQUIRE throws; /analyze can't see that

        for (auto i = 0; i < BURST_ITERATIONS; ++i) {
            queue.FlushTo(&bus);
            SwitchToThread();
        }

        ctx.stop = true;
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        queue.FlushTo(&bus);

        CHECK(queue.Count() == 0);
        CHECK(dispatched > 0);

        printf("Hot-reload race (burst): dispatched=%d\n", dispatched);
    }

    TEST_CASE("Payload integrity: path string is not torn by concurrent enqueue/drain") {
        // Every enqueued event carries a known path. Every drained event must have
        // that exact path intact. Any mismatch indicates a torn write through the
        // payload buffer — the CRITICAL_SECTION prevents this.
        static constexpr DWORD RUN_MS = 100;
        static constexpr const char* EXPECTED = "assets/integrity_check.noxmesh";

        EventQueue<32> queue;
        EventBus bus;

        auto goodCount = 0;
        auto badCount = 0;

        struct IntCtx {
            int* good;
            int* bad;
        };
        IntCtx ictx{&goodCount, &badCount};

        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void* data, void* ud) {
            const auto* c = static_cast<IntCtx*>(ud);
            const auto* e = static_cast<const TestPathEvent*>(data);
            if (strcmp(e->path, "assets/integrity_check.noxmesh") == 0) ++*c->good;
            else ++*c->bad; // torn write — payload was corrupted in transit
        }, &ictx);

        ProducerCtx ctx;
        ctx.queue = &queue;
        ctx.path = EXPECTED;

        HANDLE thread = CreateThread(nullptr, 0, SteadyProducer, &ctx, 0, nullptr);
        REQUIRE(thread != nullptr);
        _Analysis_assume_(thread != nullptr); // REQUIRE throws; /analyze can't see that

        const ULONGLONG deadline = GetTickCount64() + RUN_MS;
        while (GetTickCount64() < deadline) {
            queue.FlushTo(&bus);
            SwitchToThread();
        }

        ctx.stop = true;
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        queue.FlushTo(&bus);

        CHECK(badCount == 0); // any bad payload = torn write = threading bug
        CHECK(goodCount > 0);

        printf("Hot-reload race (integrity): good=%d bad=%d\n", goodCount, badCount);
    }
}