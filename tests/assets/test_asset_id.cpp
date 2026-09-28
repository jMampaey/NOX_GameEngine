#include <doctest/doctest.h>
#include "asset_id.hpp"

#include <cstring>
#include <unordered_set>

// ── AssetID tests ──────────────────────────────────────────────────────────

namespace {

// Hash for the duplicate check — the two halves are already random
struct AssetIDHash {
    size_t operator()(const AssetID& id) const { return static_cast<size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ull)); }
};

constexpr const char* k_sample = "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47";

} // namespace

TEST_SUITE("AssetID") {

    // ── Value semantics ────────────────────────────────────────────────────

    TEST_CASE("Default and INVALID_ASSET are the all-zero, invalid ID") {
        constexpr AssetID defaulted;
        CHECK_FALSE(defaulted.IsValid());
        CHECK(defaulted == INVALID_ASSET);
        CHECK_FALSE(INVALID_ASSET.IsValid());
    }

    TEST_CASE("Equality compares both halves") {
        constexpr AssetID a{1, 2};
        CHECK(a == AssetID{1, 2});
        CHECK(a != AssetID{1, 3});
        CHECK(a != AssetID{0, 2});
        CHECK(AssetID{0, 1}.IsValid()); // either half being non-zero is enough
    }

    // ── Generate ───────────────────────────────────────────────────────────

    TEST_CASE("10,000 generated IDs contain no duplicates and no INVALID_ASSET") {
        std::unordered_set<AssetID, AssetIDHash> seen;
        seen.reserve(10000);
        for (int i = 0; i < 10000; ++i) {
            const AssetID id = AssetID::Generate();
            CHECK(id.IsValid());
            CHECK(seen.insert(id).second);
        }
    }

    TEST_CASE("Every generated ID has version nibble 4 and variant bits 10") {
        for (int i = 0; i < 1000; ++i) {
            const AssetID id = AssetID::Generate();
            CHECK(((id.hi >> 12) & 0xF) == 0x4);
            CHECK((id.lo >> 62) == 0x2);

            // Same check on the text form: "xxxxxxxx-xxxx-4xxx-[89ab]xxx-xxxxxxxxxxxx"
            char text[AssetID::kStringSize];
            REQUIRE(id.ToString(text, sizeof(text)));
            CHECK(text[14] == '4');
            CHECK(strchr("89ab", text[19]) != nullptr);
        }
    }

    // ── ToString / FromString ──────────────────────────────────────────────

    TEST_CASE("ToString -> FromString round-trips exactly") {
        for (int i = 0; i < 1000; ++i) {
            const AssetID id = AssetID::Generate();
            char text[AssetID::kStringSize];
            REQUIRE(id.ToString(text, sizeof(text)));

            AssetID parsed;
            REQUIRE(AssetID::FromString(text, &parsed));
            CHECK(parsed == id);
        }
    }

    TEST_CASE("ToString writes lowercase 8-4-4-4-12") {
        constexpr AssetID id{0x3F2A9C1E7B4D4E21ull, 0x9A0F5C8D2E6B1A47ull};
        char text[AssetID::kStringSize];
        REQUIRE(id.ToString(text, sizeof(text)));
        CHECK(strcmp(text, k_sample) == 0);
    }

    TEST_CASE("ToString keeps leading zeros in every group") {
        constexpr AssetID id{0x0000000100020003ull, 0x0004000000000005ull};
        char text[AssetID::kStringSize];
        REQUIRE(id.ToString(text, sizeof(text)));
        CHECK(strcmp(text, "00000001-0002-0003-0004-000000000005") == 0);
    }

    TEST_CASE("ToString rejects a null or too-small buffer") {
        const AssetID id = AssetID::Generate();
        CHECK_FALSE(id.ToString(nullptr, AssetID::kStringSize));

        char small[AssetID::kStringSize - 1] = {'x'};
        CHECK_FALSE(id.ToString(small, sizeof(small)));
        CHECK(small[0] == '\0'); // no partial UUID left behind
    }

    TEST_CASE("FromString parses the known sample into the right halves") {
        AssetID id;
        REQUIRE(AssetID::FromString(k_sample, &id));
        CHECK(id.hi == 0x3F2A9C1E7B4D4E21ull);
        CHECK(id.lo == 0x9A0F5C8D2E6B1A47ull);
    }

    TEST_CASE("FromString accepts uppercase hex") {
        AssetID lower, upper;
        REQUIRE(AssetID::FromString(k_sample, &lower));
        REQUIRE(AssetID::FromString("3F2A9C1E-7B4D-4E21-9A0F-5C8D2E6B1A47", &upper));
        CHECK(lower == upper);
    }

    TEST_CASE("FromString rejects malformed input and leaves the output untouched") {
        const AssetID sentinel{123, 456};
        AssetID out = sentinel;

        CHECK_FALSE(AssetID::FromString(nullptr, &out));
        CHECK_FALSE(AssetID::FromString("", &out));
        CHECK_FALSE(AssetID::FromString("3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a4", &out));   // one short
        CHECK_FALSE(AssetID::FromString("3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a470", &out)); // one long
        CHECK_FALSE(AssetID::FromString("3f2a9c1e07b4d-4e21-9a0f-5c8d2e6b1a47", &out));  // hyphen replaced
        CHECK_FALSE(AssetID::FromString("3f2a9c1-e7b4d-4e21-9a0f-5c8d2e6b1a47", &out));  // hyphen moved
        CHECK_FALSE(AssetID::FromString("3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a4g", &out));  // non-hex
        CHECK_FALSE(AssetID::FromString("{3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a4}", &out)); // braces
        CHECK(out == sentinel);

        CHECK_FALSE(AssetID::FromString(k_sample, nullptr));
    }

    TEST_CASE("FromString accepts the all-zero UUID as INVALID_ASSET") {
        AssetID out{1, 1};
        CHECK(AssetID::FromString("00000000-0000-0000-0000-000000000000", &out));
        CHECK(out == INVALID_ASSET);
    }

    // ── MakeCookedPath ─────────────────────────────────────────────────────

    TEST_CASE("MakeCookedPath builds <root>/<uuid>.noxmesh and .noxtex") {
        AssetID id;
        REQUIRE(AssetID::FromString(k_sample, &id));
        char path[128];

        REQUIRE(MakeCookedPath(path, sizeof(path), "assets", id, AssetType::Mesh));
        CHECK(strcmp(path, "assets/3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47.noxmesh") == 0);

        REQUIRE(MakeCookedPath(path, sizeof(path), "assets", id, AssetType::Texture));
        CHECK(strcmp(path, "assets/3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47.noxtex") == 0);
    }

    TEST_CASE("MakeCookedPath doesn't double an existing trailing separator") {
        AssetID id;
        REQUIRE(AssetID::FromString(k_sample, &id));
        char path[128];

        REQUIRE(MakeCookedPath(path, sizeof(path), "assets/", id, AssetType::Mesh));
        CHECK(strcmp(path, "assets/3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47.noxmesh") == 0);

        REQUIRE(MakeCookedPath(path, sizeof(path), "assets\\", id, AssetType::Mesh));
        CHECK(strcmp(path, "assets\\3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47.noxmesh") == 0);
    }

    TEST_CASE("MakeCookedPath fails instead of truncating when the buffer is too small") {
        AssetID id;
        REQUIRE(AssetID::FromString(k_sample, &id));

        // "assets/" + 36 + ".noxmesh" = 51 chars → needs 52 bytes
        char exact[52];
        CHECK(MakeCookedPath(exact, sizeof(exact), "assets", id, AssetType::Mesh));

        char oneShort[51];
        CHECK_FALSE(MakeCookedPath(oneShort, sizeof(oneShort), "assets", id, AssetType::Mesh));
        CHECK(oneShort[0] == '\0');
    }

    TEST_CASE("MakeCookedPath rejects a null root, an invalid ID and an unknown type") {
        AssetID id;
        REQUIRE(AssetID::FromString(k_sample, &id));
        char path[128] = "untouched";

        CHECK_FALSE(MakeCookedPath(path, sizeof(path), nullptr, id, AssetType::Mesh));
        CHECK(path[0] == '\0');
        CHECK_FALSE(MakeCookedPath(path, sizeof(path), "assets", INVALID_ASSET, AssetType::Mesh));
        CHECK_FALSE(MakeCookedPath(path, sizeof(path), "assets", id, static_cast<AssetType>(99)));
        CHECK_FALSE(MakeCookedPath(nullptr, 128, "assets", id, AssetType::Mesh));
    }
}