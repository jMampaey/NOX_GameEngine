#include <doctest/doctest.h>
#include "material_registry.hpp"
#include "nox_mat.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

// ── MaterialRegistry (Phase 19) ───────────────────────────────
// Cooked .noxmtl files written straight into a scratch folder (no cooker), and
// a recording renderer behind the TextureRegistry.

namespace {

    struct Cache {
        TestFiles::ScratchDir dir{"material_registry"};
        MaterialRegistry materials;
        TextureRegistry       textures;
        RecordingRenderer     renderer;

        Cache() {
            materials.Init(dir.root.c_str());
            textures.Init(dir.root.c_str());
        }
        ~Cache() {
            materials.Shutdown();
            textures.Shutdown(&renderer);
        }

        // Rewrite a cooked file with one field broken
        bool WriteRaw(const AssetID id, const void* data, const size_t size) const {
            char path[512];
            if (!MakeCookedPath(path, sizeof(path), dir.root.c_str(), id, AssetType::Material)) return false;
            FILE* f = nullptr;
            if (fopen_s(&f, path, "wb") != 0 || !f) return false;
            const bool ok = fwrite(data, 1, size, f) == size;
            fclose(f);
            return ok;
        }
    };

    NoxMatFile Valid(const AssetID id) {
        NoxMatFile file{};
        file.magic   = NOX_MAT_MAGIC;
        file.version = NOX_MAT_VERSION;
        file.id      = id;
        file.tint    = 0xFFFFFFFF;
        return file;
    }

} // namespace

TEST_SUITE("MaterialRegistry") {

    TEST_CASE("Request loads at FlushPending; until then Resolve is the white fallback") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0x336699FF));

        c.materials.Request(id);
        CHECK(c.materials.Get(id) == nullptr);
        CHECK(c.materials.Resolve(id, &c.textures).tint == 0xFFFFFFFFu);
        CHECK(c.materials.Resolve(id, &c.textures).texture == INVALID_TEXTURE);

        c.materials.FlushPending(&c.textures);
        REQUIRE(c.materials.Get(id) != nullptr);
        CHECK(c.materials.Get(id)->tint == 0x336699FFu);
        CHECK(c.materials.Resolve(id, &c.textures).tint == 0x336699FFu);
    }

    TEST_CASE("Loading a material requests its texture; Resolve follows the texture's handle") {
        Cache         c;
        const AssetID texture  = AssetID::Generate();
        const AssetID material = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedTexture(c.dir.root, texture));
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, material, texture));

        c.materials.Request(material);
        c.materials.FlushPending(&c.textures);
        CHECK(c.textures.Count() == 1); // requested, not loaded yet
        CHECK(c.materials.Resolve(material, &c.textures).texture == INVALID_TEXTURE);

        c.textures.FlushPending(&c.renderer);
        const TextureHandle first = c.textures.Get(texture);
        REQUIRE(first != INVALID_TEXTURE);
        CHECK(c.materials.Resolve(material, &c.textures).texture == first);

        // A texture hot reload issues a new handle; the material follows it
        c.textures.MarkStale(texture);
        c.textures.FlushPending(&c.renderer);
        CHECK(c.textures.Get(texture) != first);
        CHECK(c.materials.Resolve(material, &c.textures).texture == c.textures.Get(texture));
    }

    TEST_CASE("An untextured material requests no texture") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id));
        c.materials.Request(id);
        c.materials.FlushPending(&c.textures);
        CHECK(c.materials.Get(id) != nullptr);
        CHECK(c.textures.Count() == 0);
    }

    TEST_CASE("A material requested before it was cooked loads once it is marked stale") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        c.materials.Request(id);
        c.materials.FlushPending(&c.textures);
        CHECK(c.materials.Get(id) == nullptr);
        CHECK(c.materials.Count() == 1); // still registered

        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0x10203040));
        c.materials.MarkStale(id);
        c.materials.FlushPending(&c.textures);
        REQUIRE(c.materials.Get(id) != nullptr);
        CHECK(c.materials.Get(id)->tint == 0x10203040u);
    }

    TEST_CASE("Hot reload picks up a new version; a broken one keeps the old") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0x11111111));
        REQUIRE(c.materials.Load(id));

        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0x22222222));
        c.materials.MarkStale(id);
        c.materials.FlushPending(&c.textures);
        CHECK(c.materials.Get(id)->tint == 0x22222222u);

        const uint8_t garbage[5] = {1, 2, 3, 4, 5};
        REQUIRE(c.WriteRaw(id, garbage, sizeof(garbage)));
        c.materials.MarkStale(id);
        c.materials.FlushPending(&c.textures);
        REQUIRE(c.materials.Get(id) != nullptr);
        CHECK(c.materials.Get(id)->tint == 0x22222222u);
    }

    TEST_CASE("Invalid cooked files are refused") {
        Cache         c;
        const AssetID id = AssetID::Generate();

        NoxMatFile badMagic = Valid(id);
        badMagic.magic      = NOX_MAT_MAGIC + 1;
        REQUIRE(c.WriteRaw(id, &badMagic, sizeof(badMagic)));
        CHECK_FALSE(c.materials.Load(id));

        NoxMatFile badVersion = Valid(id);
        badVersion.version    = NOX_MAT_VERSION + 1;
        REQUIRE(c.WriteRaw(id, &badVersion, sizeof(badVersion)));
        CHECK_FALSE(c.materials.Load(id));

        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0xFFFFFFFF, AssetID::Generate()));
        CHECK_FALSE(c.materials.Load(id)); // header names another asset

        const NoxMatFile valid = Valid(id);
        REQUIRE(c.WriteRaw(id, &valid, sizeof(valid) - 1)); // truncated
        CHECK_FALSE(c.materials.Load(id));

        uint8_t padded[sizeof(NoxMatFile) + 1] = {};
        std::memcpy(padded, &valid, sizeof(valid));
        REQUIRE(c.WriteRaw(id, padded, sizeof(padded))); // trailing bytes
        CHECK_FALSE(c.materials.Load(id));

        REQUIRE(c.WriteRaw(id, &valid, sizeof(valid)));
        CHECK(c.materials.Load(id)); // and the same ID loads once the file is right
    }

    TEST_CASE("Unknown, invalid and unloaded IDs resolve to white") {
        Cache c;
        CHECK(c.materials.Get(INVALID_ASSET) == nullptr);
        CHECK(c.materials.Resolve(INVALID_ASSET, &c.textures).tint == 0xFFFFFFFFu);
        CHECK(c.materials.Resolve(AssetID::Generate(), nullptr).texture == INVALID_TEXTURE);
    }

    TEST_CASE("Unload, ForEach, Count and Shutdown") {
        Cache         c;
        const AssetID a = AssetID::Generate();
        const AssetID b = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, a, INVALID_ASSET, 0xAAAAAAAA));
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, b, INVALID_ASSET, 0xBBBBBBBB));
        REQUIRE(c.materials.Load(a));
        REQUIRE(c.materials.Load(b));

        uint32_t visited = 0;
        c.materials.ForEach([&](const AssetID& id, const MaterialData& data) {
            ++visited;
            CHECK(data.tint == (id == a ? 0xAAAAAAAAu : 0xBBBBBBBBu));
        });
        CHECK(visited == 2);

        c.materials.Unload(a);
        CHECK(c.materials.Get(a) == nullptr);
        CHECK(c.materials.Count() == 1);

        c.materials.Shutdown();
        CHECK(c.materials.Get(b) == nullptr);
        CHECK(c.materials.Count() == 0);
    }

    TEST_CASE("At full capacity a hot reload still works, and one more material is refused") {
        Cache                c;
        std::vector<AssetID> ids;
        for (uint32_t i = 0; i < MATERIAL_REGISTRY_CAPACITY; ++i) {
            ids.push_back(AssetID::Generate());
            REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, ids.back(), INVALID_ASSET, i));
            REQUIRE(c.materials.Load(ids.back()));
        }

        // The reload needs the old and the new version at once: the pool's spare slot
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, ids[7], INVALID_ASSET, 0xDEADBEEF));
        c.materials.MarkStale(ids[7]);
        c.materials.FlushPending(&c.textures);
        CHECK(c.materials.Get(ids[7])->tint == 0xDEADBEEFu);

        const AssetID extra = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, extra));
        CHECK_FALSE(c.materials.Load(extra));
        CHECK(c.materials.Get(ids[0])->tint == 0u); // the rest untouched
    }

    TEST_CASE("Set overwrites a loaded material in place and requests its new texture") {
        Cache         c;
        const AssetID id      = AssetID::Generate();
        const AssetID texture = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id, INVALID_ASSET, 0x11111111));
        REQUIRE(c.materials.Load(id));

        CHECK(c.materials.Set(id, MaterialData{texture, 0x22222222}));
        CHECK(c.materials.Get(id)->tint == 0x22222222u);
        CHECK(c.materials.Resolve(id, &c.textures).tint == 0x22222222u);

        CHECK(c.textures.Count() == 0);
        c.materials.FlushPending(&c.textures);
        CHECK(c.textures.Count() == 1);

        // Not loaded, or not a material: refused
        CHECK_FALSE(c.materials.Set(AssetID::Generate(), MaterialData{}));
        CHECK_FALSE(c.materials.Set(INVALID_ASSET, MaterialData{}));
    }

    TEST_CASE("IsPending is true from a request or MarkStale until FlushPending") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(c.dir.root, id));
        CHECK_FALSE(c.materials.IsPending(id));

        c.materials.Request(id);
        CHECK(c.materials.IsPending(id));
        c.materials.FlushPending(&c.textures);
        CHECK_FALSE(c.materials.IsPending(id));

        c.materials.MarkStale(id);
        CHECK(c.materials.IsPending(id));
        c.materials.FlushPending(&c.textures);
        CHECK_FALSE(c.materials.IsPending(id));
        CHECK_FALSE(c.materials.IsPending(INVALID_ASSET));
    }

    TEST_CASE("MaterialData compares by texture and tint") {
        const AssetID texture = AssetID::Generate();
        CHECK(MaterialData{texture, 5} == MaterialData{texture, 5});
        CHECK_FALSE(MaterialData{texture, 5} == MaterialData{texture, 6});
        CHECK_FALSE(MaterialData{texture, 5} == MaterialData{INVALID_ASSET, 5});
    }
}