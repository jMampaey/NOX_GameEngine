#include <doctest/doctest.h>
#include "asset_reloader.hpp"
#include "asset_events.hpp"
#include "event_bus.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

// ── AssetReloader tests (Phase 14, Revision 2) ─────────────────────────────
// Asset events mark the matching registry stale, with no game.dll involved.

namespace {

struct Reload {
    TestFiles::ScratchDir dir{"asset_reloader"};
    EventBus              bus;
    MeshRegistry          meshes;
    TextureRegistry       textures;
    MaterialRegistry materials;
    RecordingRenderer     renderer;
    AssetReloader         reloader;

    Reload() {
        meshes.Init(dir.root.c_str());
        textures.Init(dir.root.c_str());
        materials.Init(dir.root.c_str());
        reloader.Init(&bus, &meshes, &textures, &materials);
    }
};

} // namespace

TEST_SUITE("AssetReloader") {

    TEST_CASE("EVENT_ASSET_UPDATED reloads a mesh, a texture event leaves meshes alone") {
        Reload r;
        const AssetID mesh = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMesh(r.dir.root, mesh));
        const MeshHandle before = r.meshes.Load(mesh, &r.renderer);

        // Same ID, wrong type: must not touch the mesh registry
        const AssetUpdatedEvent asTexture{mesh, AssetType::Texture};
        r.bus.Publish(EVENT_ASSET_UPDATED, &asTexture);
        r.meshes.FlushPending(&r.renderer);
        CHECK(r.meshes.Get(mesh) == before);

        const AssetUpdatedEvent asMesh{mesh, AssetType::Mesh};
        r.bus.Publish(EVENT_ASSET_UPDATED, &asMesh);
        r.meshes.FlushPending(&r.renderer);
        CHECK(r.meshes.Get(mesh) != before);
    }

    TEST_CASE("EVENT_ASSET_ADDED loads a texture that was requested before it existed") {
        Reload r;
        const AssetID texture = AssetID::Generate();
        r.textures.Request(texture);
        r.textures.FlushPending(&r.renderer); // not cooked yet
        REQUIRE(r.textures.Get(texture) == INVALID_TEXTURE);

        REQUIRE(TestFiles::WriteCookedTexture(r.dir.root, texture));
        AssetAddedEvent added;
        added.id   = texture;
        added.type = AssetType::Texture;
        r.bus.Publish(EVENT_ASSET_ADDED, &added);
        r.textures.FlushPending(&r.renderer);
        CHECK(r.textures.Get(texture) != INVALID_TEXTURE);
    }

    TEST_CASE("After Shutdown, events no longer reach the registries") {
        Reload r;
        const AssetID mesh = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMesh(r.dir.root, mesh));
        const MeshHandle before = r.meshes.Load(mesh, &r.renderer);

        r.reloader.Shutdown();
        const AssetUpdatedEvent updated{mesh, AssetType::Mesh};
        r.bus.Publish(EVENT_ASSET_UPDATED, &updated);
        r.meshes.FlushPending(&r.renderer);
        CHECK(r.meshes.Get(mesh) == before);
    }

    TEST_CASE("EVENT_ASSET_UPDATED hot-reloads a material (Phase 19)") {
        Reload r;
        const AssetID material = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(r.dir.root, material, INVALID_ASSET, 0x11111111));
        REQUIRE(r.materials.Load(material));

        REQUIRE(TestFiles::WriteCookedMaterial(r.dir.root, material, INVALID_ASSET, 0x22222222));
        const AssetUpdatedEvent asMesh{material, AssetType::Mesh}; // wrong type: ignored
        r.bus.Publish(EVENT_ASSET_UPDATED, &asMesh);
        r.materials.FlushPending(&r.textures);
        CHECK(r.materials.Get(material)->tint == 0x11111111u);

        const AssetUpdatedEvent asMaterial{material, AssetType::Material};
        r.bus.Publish(EVENT_ASSET_UPDATED, &asMaterial);
        r.materials.FlushPending(&r.textures);
        REQUIRE(r.materials.Get(material) != nullptr);
        CHECK(r.materials.Get(material)->tint == 0x22222222u);
    }

    TEST_CASE("A held material is not reloaded when its file changes, releasing the hold lets it") {
        Reload r;
        const AssetID material = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(r.dir.root, material, INVALID_ASSET, 0x11111111));
        REQUIRE(r.materials.Load(material));

        bool held = true;
        r.reloader.SetMaterialHold([&](const AssetID& id) { return held && id == material; });

        REQUIRE(TestFiles::WriteCookedMaterial(r.dir.root, material, INVALID_ASSET, 0x22222222));
        const AssetUpdatedEvent updated{material, AssetType::Material};
        r.bus.Publish(EVENT_ASSET_UPDATED, &updated);
        r.materials.FlushPending(&r.textures);
        CHECK(r.materials.Get(material)->tint == 0x11111111u); // kept as it was

        held = false;
        r.bus.Publish(EVENT_ASSET_UPDATED, &updated);
        r.materials.FlushPending(&r.textures);
        CHECK(r.materials.Get(material)->tint == 0x22222222u);
    }
}