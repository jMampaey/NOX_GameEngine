#include <doctest/doctest.h>
#include "material_registry.hpp"
#include "types.hpp"

#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

static Material RedMat() { return {1, 0xFF0000FF}; } // tex=1, red tint
static Material GreenMat() { return {2, 0xFF00FF00}; } // tex=2, green tint
[[maybe_unused]] static Material WhiteMat() { return {}; } // defaults: INVALID_TEXTURE, white

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("MaterialRegistry") {
    // ── Create / Resolve ───────────────────────────────────────────────────

    TEST_CASE("Create returns a valid handle") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("test", RedMat());
        CHECK(h != INVALID_MATERIAL);
    }

    TEST_CASE("Resolve round-trips material data") {
        MaterialRegistry reg;
        Material src = RedMat();
        const MaterialHandle h = reg.Create("red", src);

        const auto [texture, tint] = reg.Resolve(h);
        CHECK(texture == src.texture);
        CHECK(tint == src.tint);
    }

    TEST_CASE("Resolve with INVALID_MATERIAL returns white fallback") {
        const MaterialRegistry reg;
        const auto [texture, tint] = reg.Resolve(INVALID_MATERIAL);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Resolve with unknown handle returns white fallback") {
        const MaterialRegistry reg;
        const auto [texture, tint] = reg.Resolve(9999u);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Create with null name falls back to 'unnamed'") {
        MaterialRegistry reg;
        MaterialHandle h = reg.Create(nullptr, RedMat());
        REQUIRE(h != INVALID_MATERIAL);

        const MaterialAsset* a = reg.Get(h);
        REQUIRE(a != nullptr);
        CHECK(strcmp(a->name, "unnamed") == 0);
    }

    // ── Duplicate names ────────────────────────────────────────────────────

    TEST_CASE("Duplicate names are allowed and get distinct handles") {
        MaterialRegistry reg;
        MaterialHandle h1 = reg.Create("stone", RedMat());
        MaterialHandle h2 = reg.Create("stone", GreenMat());

        CHECK(h1 != INVALID_MATERIAL);
        CHECK(h2 != INVALID_MATERIAL);
        CHECK(h1 != h2);

        // Each resolves to its own material
        CHECK(reg.Resolve(h1).tint == RedMat().tint);
        CHECK(reg.Resolve(h2).tint == GreenMat().tint);
    }

    // ── SetMaterial ────────────────────────────────────────────────────────

    TEST_CASE("SetMaterial mutation visible via Resolve") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("mut", RedMat());

        reg.SetMaterial(h, GreenMat());

        const auto [texture, tint] = reg.Resolve(h);
        CHECK(texture == GreenMat().texture);
        CHECK(tint == GreenMat().tint);
    }

    TEST_CASE("SetMaterial on INVALID_MATERIAL is a no-op") {
        MaterialRegistry reg;
        // Should not crash
        reg.SetMaterial(INVALID_MATERIAL, RedMat());
    }

    TEST_CASE("SetMaterial on unknown handle is a no-op") {
        MaterialRegistry reg;
        reg.SetMaterial(9999u, RedMat()); // should not crash
    }

    // ── Destroy ────────────────────────────────────────────────────────────

    TEST_CASE("Resolve after Destroy returns white fallback") {
        MaterialRegistry reg;
        MaterialHandle h = reg.Create("temp", RedMat());
        REQUIRE(h != INVALID_MATERIAL);

        reg.Destroy(h);

        auto [texture, tint] = reg.Resolve(h);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Destroy decrements Count") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("a", RedMat());
        reg.Create("b", GreenMat());
        CHECK(reg.Count() == 2);

        reg.Destroy(h);
        CHECK(reg.Count() == 1);
    }

    TEST_CASE("Destroy on INVALID_MATERIAL is a no-op") {
        MaterialRegistry reg;
        reg.Create("x", RedMat());
        uint32_t before = reg.Count();
        reg.Destroy(INVALID_MATERIAL);
        CHECK(reg.Count() == before);
    }

    TEST_CASE("Destroy on already-destroyed handle is a no-op") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("once", RedMat());
        reg.Destroy(h);
        uint32_t before = reg.Count();
        reg.Destroy(h); // second destroy — should not crash or double-decrement
        CHECK(reg.Count() == before);
    }

    TEST_CASE("Slot can be reused after Destroy") {
        MaterialRegistry reg;
        MaterialHandle h1 = reg.Create("first", RedMat());
        reg.Destroy(h1);

        // New entry should succeed (slot freed)
        MaterialHandle h2 = reg.Create("second", GreenMat());
        CHECK(h2 != INVALID_MATERIAL);
        CHECK(h2 != h1); // handle must differ — never reused
        CHECK(reg.Resolve(h2).tint == GreenMat().tint);
    }

    // ── Rename ─────────────────────────────────────────────────────────────

    TEST_CASE("Rename updates display name") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("old", RedMat());
        reg.Rename(h, "new");

        const MaterialAsset* a = reg.Get(h);
        REQUIRE(a != nullptr);
        CHECK(strcmp(a->name, "new") == 0);
    }

    TEST_CASE("Rename on INVALID_MATERIAL is a no-op") {
        MaterialRegistry reg;
        reg.Rename(INVALID_MATERIAL, "x"); // should not crash
    }

    // ── Get ────────────────────────────────────────────────────────────────

    TEST_CASE("Get returns nullptr for INVALID_MATERIAL") {
        const MaterialRegistry reg;
        CHECK(reg.Get(INVALID_MATERIAL) == nullptr);
    }

    TEST_CASE("Get returns nullptr for unknown handle") {
        const MaterialRegistry reg;
        CHECK(reg.Get(9999u) == nullptr);
    }

    TEST_CASE("Get returns nullptr after Destroy") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("x", RedMat());
        reg.Destroy(h);
        CHECK(reg.Get(h) == nullptr);
    }

    // ── ForEach ────────────────────────────────────────────────────────────

    TEST_CASE("ForEach visits all live entries") {
        MaterialRegistry reg;
        MaterialHandle hA = reg.Create("a", RedMat());
        MaterialHandle hB = reg.Create("b", GreenMat());

        uint32_t visited = 0;
        auto sawA = false, sawB = false;
        reg.ForEach([&](const MaterialHandle h, [[maybe_unused]] const MaterialAsset& asset) {
            ++visited;
            if (h == hA) sawA = true;
            if (h == hB) sawB = true;
        });

        CHECK(visited == 2);
        CHECK(sawA);
        CHECK(sawB);
    }

    TEST_CASE("ForEach skips destroyed entries") {
        MaterialRegistry reg;
        const MaterialHandle hA = reg.Create("a", RedMat());
        [[maybe_unused]] MaterialHandle hB = reg.Create("b", GreenMat());
        reg.Destroy(hA);

        uint32_t visited = 0;
        auto sawA = false;
        reg.ForEach([&](const MaterialHandle h, const MaterialAsset&) {
            ++visited;
            if (h == hA) sawA = true;
        });

        CHECK(visited == 1);
        CHECK(!sawA);
    }

    TEST_CASE("ForEach on empty registry visits nothing") {
        const MaterialRegistry reg;
        uint32_t visited = 0;
        reg.ForEach([&](MaterialHandle, const MaterialAsset&) { ++visited; });
        CHECK(visited == 0);
    }

    // ── Count ──────────────────────────────────────────────────────────────

    TEST_CASE("Count reflects creates and destroys") {
        MaterialRegistry reg;
        CHECK(reg.Count() == 0);

        MaterialHandle h1 = reg.Create("x", RedMat());
        CHECK(reg.Count() == 1);

        MaterialHandle h2 = reg.Create("y", GreenMat());
        CHECK(reg.Count() == 2);

        reg.Destroy(h1);
        CHECK(reg.Count() == 1);

        reg.Destroy(h2);
        CHECK(reg.Count() == 0);
    }

    // ── Shutdown ───────────────────────────────────────────────────────────

    TEST_CASE("Shutdown clears all entries") {
        MaterialRegistry reg;
        MaterialHandle h1 = reg.Create("a", RedMat());
        MaterialHandle h2 = reg.Create("b", GreenMat());

        reg.Shutdown();

        CHECK(reg.Count() == 0);
        CHECK(reg.Get(h1) == nullptr);
        CHECK(reg.Get(h2) == nullptr);
        CHECK(reg.Resolve(h1).texture == INVALID_TEXTURE);
    }

    TEST_CASE("Handles are unique across Shutdown and reinit") {
        MaterialRegistry reg;
        MaterialHandle h1 = reg.Create("first", RedMat());
        reg.Shutdown();

        // After shutdown, new creates must not reuse the old handle value
        const MaterialHandle h2 = reg.Create("second", GreenMat());
        CHECK(h2 != h1);
    }
}
