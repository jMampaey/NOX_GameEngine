#include <doctest/doctest.h>
#include "material_registry.hpp"
#include "texture_registry.hpp"
#include "types.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstring>

// ── MaterialRegistry tests ─────────────────────────────────────────────────
// Since Phase 14 a material stores its texture's AssetID; Resolve looks the
// current TextureHandle up in a TextureRegistry each call. The suites below
// cover the registry's own bookkeeping (no textures needed) and the texture
// resolution against a real TextureRegistry loading real cooked files.

namespace {

// Two arbitrary, distinct texture asset IDs and tints
const AssetID k_redTexture   = {0x1111111111114111ull, 0x8111111111111111ull};
const AssetID k_greenTexture = {0x2222222222224222ull, 0x8222222222222222ull};
constexpr uint32_t k_red   = 0xFF0000FF;
constexpr uint32_t k_green = 0xFF00FF00;

} // namespace

TEST_SUITE("MaterialRegistry") {
    // ── Create / Get ───────────────────────────────────────────────────────

    TEST_CASE("Create returns a valid handle") {
        MaterialRegistry reg;
        CHECK(reg.Create("test", k_redTexture, k_red) != INVALID_MATERIAL);
    }

    TEST_CASE("Create stores the texture asset and tint") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("red", k_redTexture, k_red);

        const MaterialAsset* a = reg.Get(h);
        REQUIRE(a != nullptr);
        CHECK(a->texture == k_redTexture);
        CHECK(a->tint == k_red);
    }

    TEST_CASE("Create defaults to an untextured white material") {
        MaterialRegistry reg;
        const MaterialAsset* a = reg.Get(reg.Create("plain"));
        REQUIRE(a != nullptr);
        CHECK_FALSE(a->texture.IsValid());
        CHECK(a->tint == 0xFFFFFFFF);
    }

    TEST_CASE("Create with null name falls back to 'unnamed'") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create(nullptr, k_redTexture, k_red);
        REQUIRE(h != INVALID_MATERIAL);

        const MaterialAsset* a = reg.Get(h);
        REQUIRE(a != nullptr);
        CHECK(strcmp(a->name, "unnamed") == 0);
    }

    // ── Resolve without textures ───────────────────────────────────────────

    TEST_CASE("Resolve with INVALID_MATERIAL returns white fallback") {
        const MaterialRegistry reg;
        const auto [texture, tint] = reg.Resolve(INVALID_MATERIAL, nullptr);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Resolve with unknown handle returns white fallback") {
        const MaterialRegistry reg;
        const auto [texture, tint] = reg.Resolve(9999u, nullptr);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Resolve without a texture registry keeps the tint, untextured") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("red", k_redTexture, k_red);

        const auto [texture, tint] = reg.Resolve(h, nullptr);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == k_red);
    }

    // ── Duplicate names ────────────────────────────────────────────────────

    TEST_CASE("Duplicate names are allowed and get distinct handles") {
        MaterialRegistry reg;
        const MaterialHandle h1 = reg.Create("stone", k_redTexture, k_red);
        const MaterialHandle h2 = reg.Create("stone", k_greenTexture, k_green);

        CHECK(h1 != INVALID_MATERIAL);
        CHECK(h2 != INVALID_MATERIAL);
        CHECK(h1 != h2);

        // Each resolves to its own material
        CHECK(reg.Resolve(h1, nullptr).tint == k_red);
        CHECK(reg.Resolve(h2, nullptr).tint == k_green);
    }

    // ── SetTexture / SetTint ───────────────────────────────────────────────

    TEST_CASE("SetTexture and SetTint are visible through Get and Resolve") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("mut", k_redTexture, k_red);

        reg.SetTexture(h, k_greenTexture);
        reg.SetTint(h, k_green);

        const MaterialAsset* a = reg.Get(h);
        REQUIRE(a != nullptr);
        CHECK(a->texture == k_greenTexture);
        CHECK(reg.Resolve(h, nullptr).tint == k_green);

        reg.SetTexture(h, INVALID_ASSET); // back to untextured
        CHECK_FALSE(reg.Get(h)->texture.IsValid());
    }

    TEST_CASE("SetTexture / SetTint on INVALID_MATERIAL or unknown handles are no-ops") {
        MaterialRegistry reg;
        // Should not crash
        reg.SetTexture(INVALID_MATERIAL, k_redTexture);
        reg.SetTint(INVALID_MATERIAL, k_red);
        reg.SetTexture(9999u, k_redTexture);
        reg.SetTint(9999u, k_red);
        CHECK(reg.Count() == 0);
    }

    // ── Destroy ────────────────────────────────────────────────────────────

    TEST_CASE("Resolve after Destroy returns white fallback") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("temp", k_redTexture, k_red);
        REQUIRE(h != INVALID_MATERIAL);

        reg.Destroy(h);

        const auto [texture, tint] = reg.Resolve(h, nullptr);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Destroy decrements Count") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("a", k_redTexture, k_red);
        reg.Create("b", k_greenTexture, k_green);
        CHECK(reg.Count() == 2);

        reg.Destroy(h);
        CHECK(reg.Count() == 1);
    }

    TEST_CASE("Destroy on INVALID_MATERIAL is a no-op") {
        MaterialRegistry reg;
        reg.Create("x", k_redTexture, k_red);
        const uint32_t before = reg.Count();
        reg.Destroy(INVALID_MATERIAL);
        CHECK(reg.Count() == before);
    }

    TEST_CASE("Destroy on already-destroyed handle is a no-op") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("once", k_redTexture, k_red);
        reg.Destroy(h);
        const uint32_t before = reg.Count();
        reg.Destroy(h); // second destroy — should not crash or double-decrement
        CHECK(reg.Count() == before);
    }

    TEST_CASE("Slot can be reused after Destroy") {
        MaterialRegistry reg;
        const MaterialHandle h1 = reg.Create("first", k_redTexture, k_red);
        reg.Destroy(h1);

        // New entry should succeed (slot freed)
        const MaterialHandle h2 = reg.Create("second", k_greenTexture, k_green);
        CHECK(h2 != INVALID_MATERIAL);
        CHECK(h2 != h1); // handle must differ — never reused
        CHECK(reg.Resolve(h2, nullptr).tint == k_green);
    }

    // ── Rename ─────────────────────────────────────────────────────────────

    TEST_CASE("Rename updates display name") {
        MaterialRegistry reg;
        const MaterialHandle h = reg.Create("old", k_redTexture, k_red);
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
        const MaterialHandle h = reg.Create("x", k_redTexture, k_red);
        reg.Destroy(h);
        CHECK(reg.Get(h) == nullptr);
    }

    // ── ForEach ────────────────────────────────────────────────────────────

    TEST_CASE("ForEach visits all live entries") {
        MaterialRegistry reg;
        const MaterialHandle hA = reg.Create("a", k_redTexture, k_red);
        const MaterialHandle hB = reg.Create("b", k_greenTexture, k_green);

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
        const MaterialHandle hA = reg.Create("a", k_redTexture, k_red);
        reg.Create("b", k_greenTexture, k_green);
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

        const MaterialHandle h1 = reg.Create("x", k_redTexture, k_red);
        CHECK(reg.Count() == 1);

        const MaterialHandle h2 = reg.Create("y", k_greenTexture, k_green);
        CHECK(reg.Count() == 2);

        reg.Destroy(h1);
        CHECK(reg.Count() == 1);

        reg.Destroy(h2);
        CHECK(reg.Count() == 0);
    }

    // ── Shutdown ───────────────────────────────────────────────────────────

    TEST_CASE("Shutdown clears all entries") {
        MaterialRegistry reg;
        const MaterialHandle h1 = reg.Create("a", k_redTexture, k_red);
        const MaterialHandle h2 = reg.Create("b", k_greenTexture, k_green);

        reg.Shutdown();

        CHECK(reg.Count() == 0);
        CHECK(reg.Get(h1) == nullptr);
        CHECK(reg.Get(h2) == nullptr);
        CHECK(reg.Resolve(h1, nullptr).texture == INVALID_TEXTURE);
    }

    TEST_CASE("Handles are unique across Shutdown and reinit") {
        MaterialRegistry reg;
        const MaterialHandle h1 = reg.Create("first", k_redTexture, k_red);
        reg.Shutdown();

        // After shutdown, new creates must not reuse the old handle value
        const MaterialHandle h2 = reg.Create("second", k_greenTexture, k_green);
        CHECK(h2 != h1);
    }
}

// ── Texture resolution ─────────────────────────────────────────────────────

TEST_SUITE("MaterialRegistry - texture resolution") {

    TEST_CASE("Resolve returns the registry's handle for a loaded texture") {
        TestFiles::ScratchDir dir("material_resolve_loaded");
        const AssetID texture = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedTexture(dir.root, texture));

        RecordingRenderer renderer;
        TextureRegistry textures;
        textures.Init(dir.root.c_str());
        const TextureHandle loaded = textures.Load(texture, &renderer);
        REQUIRE(loaded != INVALID_TEXTURE);

        MaterialRegistry materials;
        const MaterialHandle h = materials.Create("wood", texture, k_red);
        const auto [resolvedTexture, tint] = materials.Resolve(h, &textures);
        CHECK(resolvedTexture == loaded);
        CHECK(tint == k_red);
    }

    TEST_CASE("Resolve of a texture that isn't loaded is untextured, not an error") {
        const TextureRegistry textures;
        MaterialRegistry materials;
        const MaterialHandle h = materials.Create("wood", AssetID::Generate(), k_red);

        const auto [texture, tint] = materials.Resolve(h, &textures);
        CHECK(texture == INVALID_TEXTURE);
        CHECK(tint == k_red);
    }

    TEST_CASE("An untextured material stays untextured with a registry") {
        TestFiles::ScratchDir dir("material_resolve_untextured");
        const AssetID texture = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedTexture(dir.root, texture));

        RecordingRenderer renderer;
        TextureRegistry textures;
        textures.Init(dir.root.c_str());
        textures.Load(texture, &renderer);

        MaterialRegistry materials;
        CHECK(materials.Resolve(materials.Create("plain"), &textures).texture == INVALID_TEXTURE);
    }

    TEST_CASE("Resolve follows a texture hot reload to the new handle") {
        // The reason MaterialAsset stores an AssetID: a hot reload issues a new
        // handle, and a material that stored the old one would draw a destroyed
        // (or, after slot reuse, a different) texture
        TestFiles::ScratchDir dir("material_resolve_reload");
        const AssetID texture = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedTexture(dir.root, texture));

        RecordingRenderer renderer;
        TextureRegistry textures;
        textures.Init(dir.root.c_str());
        const TextureHandle before = textures.Load(texture, &renderer);

        MaterialRegistry materials;
        const MaterialHandle h = materials.Create("wood", texture);
        REQUIRE(materials.Resolve(h, &textures).texture == before);

        textures.MarkStale(texture);
        textures.FlushPending(&renderer);

        const TextureHandle after = textures.Get(texture);
        REQUIRE(after != before);
        CHECK(materials.Resolve(h, &textures).texture == after);
    }
}
