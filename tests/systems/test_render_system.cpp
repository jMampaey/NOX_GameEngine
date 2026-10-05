#include <doctest/doctest.h>
#include "render_system.hpp"
#include "scene_assets.hpp"
#include "scene_manager.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "math.hpp"
#include "reflection.hpp"
#include "component_registry.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

// ── RenderSystem + SceneAssets tests (Phase 14, Step 3) ────────────────────
// A real scene, real registries loading real (minimal) cooked files, and the
// shared RecordingRenderer — so the tests see exactly which DrawMesh calls
// the scene produces.

namespace {

struct World {
    TestFiles::ScratchDir dir{"render_system_world"};
    SceneManager          scene;
    MaterialRegistry      materials;
    MeshRegistry          meshes;
    TextureRegistry       textures;
    RecordingRenderer     renderer;

    World() {
        meshes.Init(dir.root.c_str());
        textures.Init(dir.root.c_str());
        materials.Init(dir.root.c_str());
    }

    // A material asset (Phase 19) with a cooked file, loaded into the registry
    AssetID LoadedMaterial(const AssetID texture = INVALID_ASSET, const uint32_t tint = 0xFFFFFFFF) {
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMaterial(dir.root, id, texture, tint));
        REQUIRE(materials.Load(id));
        return id;
    }

    // A mesh asset with a cooked file, loaded into the registry
    AssetID LoadedMesh() {
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMesh(dir.root, id));
        REQUIRE(meshes.Load(id, &renderer) != INVALID_MESH);
        return id;
    }

    AssetID LoadedTexture() {
        const AssetID id = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedTexture(dir.root, id));
        REQUIRE(textures.Load(id, &renderer) != INVALID_TEXTURE);
        return id;
    }

    void Draw() {
        renderer.draws.clear();
        RenderSystem::Draw(&scene, &meshes, &materials, &textures, &renderer);
    }

    // The recorded draw of a given mesh handle, or nullptr
    const RecordingRenderer::DrawCall* DrawOf(const AssetID mesh) const {
        const MeshHandle handle = meshes.Get(mesh);
        for (const auto& call : renderer.draws)
            if (call.mesh == handle) return &call;
        return nullptr;
    }
};

} // namespace

TEST_SUITE("RenderSystem") {

    TEST_CASE("Only entities with a mesh are drawn") {
        World w;
        const EntityID withMesh = w.scene.CreateEntity("WithMesh");
        w.scene.CreateEntity("Empty");
        const EntityID onlyMaterial = w.scene.CreateEntity("OnlyMaterial");
        w.scene.SetMesh(withMesh, w.LoadedMesh());
        w.scene.SetMaterial(onlyMaterial, w.LoadedMaterial());

        w.Draw();
        CHECK(w.renderer.draws.size() == 1);
    }

    TEST_CASE("A mesh that isn't loaded is skipped without error") {
        World w;
        const EntityID loaded   = w.scene.CreateEntity("Loaded");
        const EntityID unloaded = w.scene.CreateEntity("Unloaded");
        const AssetID  mesh     = w.LoadedMesh();
        w.scene.SetMesh(loaded, mesh);
        w.scene.SetMesh(unloaded, AssetID::Generate()); // no such asset

        w.Draw();
        REQUIRE(w.renderer.draws.size() == 1);
        CHECK(w.renderer.draws[0].mesh == w.meshes.Get(mesh));
    }

    TEST_CASE("The world matrix passed to DrawMesh is the entity's world transform") {
        World w;
        const EntityID parent = w.scene.CreateEntity("Parent");
        const EntityID child  = w.scene.CreateEntity("Child");
        w.scene.SetParent(child, parent);
        w.scene.SetLocalPosition(parent, {1.f, 2.f, 3.f});
        w.scene.SetLocalRotation(parent, {0.f, 90.f, 0.f});
        w.scene.SetLocalPosition(child, {0.f, 0.f, 4.f});
        w.scene.SetLocalScale(child, {2.f, 2.f, 2.f});
        const AssetID mesh = w.LoadedMesh();
        w.scene.SetMesh(child, mesh);

        w.Draw();
        const auto* draw = w.DrawOf(mesh);
        REQUIRE(draw != nullptr);
        mat4 expected;
        w.scene.GetWorldTransform(child, &expected);
        CHECK(draw->world == expected);
    }

    TEST_CASE("Material: the texture's current handle and CombineTint(asset tint, override)") {
        World w;
        const AssetID texture = w.LoadedTexture();
        const AssetID mesh    = w.LoadedMesh();
        const AssetID material = w.LoadedMaterial(texture, 0xFF8080FF);
        const EntityID e = w.scene.CreateEntity("E");
        w.scene.SetMesh(e, mesh);
        w.scene.SetMaterial(e, material, 0x80FFFFFF);

        w.Draw();
        const auto* draw = w.DrawOf(mesh);
        REQUIRE(draw != nullptr);
        CHECK(draw->material.texture == w.textures.Get(texture));
        CHECK(draw->material.tint == Math::CombineTint(0xFF8080FF, 0x80FFFFFF));
    }

    TEST_CASE("No material, an unloaded one or a deleted one draws the white fallback") {
        World w;
        const AssetID meshA = w.LoadedMesh();
        const AssetID meshB = w.LoadedMesh();
        const AssetID meshC = w.LoadedMesh();
        const EntityID plain    = w.scene.CreateEntity("Plain");
        const EntityID unloaded = w.scene.CreateEntity("Unloaded");
        const EntityID deleted  = w.scene.CreateEntity("Deleted");
        w.scene.SetMesh(plain, meshA);
        w.scene.SetMesh(unloaded, meshB);
        w.scene.SetMesh(deleted, meshC);
        w.scene.SetMaterial(unloaded, AssetID::Generate()); // never cooked
        const AssetID gone = w.LoadedMaterial(w.LoadedTexture(), 0xFF0000FF);
        w.scene.SetMaterial(deleted, gone);
        w.materials.Unload(gone);

        w.Draw();
        for (const AssetID mesh : {meshA, meshB, meshC}) {
            const auto* draw = w.DrawOf(mesh);
            REQUIRE(draw != nullptr);
            CHECK(draw->material.texture == INVALID_TEXTURE);
            CHECK(draw->material.tint == 0xFFFFFFFF);
        }
    }

    TEST_CASE("Null scene, registry or renderer draws nothing and doesn't crash") {
        World w;
        w.scene.SetMesh(w.scene.CreateEntity("E"), w.LoadedMesh());
        RenderSystem::Draw(nullptr, &w.meshes, &w.materials, &w.textures, &w.renderer);
        RenderSystem::Draw(&w.scene, nullptr, &w.materials, &w.textures, &w.renderer);
        RenderSystem::Draw(&w.scene, &w.meshes, &w.materials, &w.textures, nullptr);
        CHECK(w.renderer.draws.empty());

        // Without a material or texture registry it still draws, untextured
        RenderSystem::Draw(&w.scene, &w.meshes, nullptr, nullptr, &w.renderer);
        CHECK(w.renderer.draws.size() == 1);
    }
}

namespace render_system_test {
    // A game-style component with one asset field of each kind, described by
    // hand (not NOX_COMPONENT) so it stays out of engine.tests' component list
    struct Props {
        AssetID mesh;
        AssetID texture;
        AssetID material;
    };
    constexpr const char* NoxComponentName(const Props*) { return "test.RenderProps"; }
    inline void NoxDescribeFields(const Props*, ComponentFieldList<Props>& f) {
        f.Add("mesh", &Props::mesh);
        f.Add("texture", &Props::texture);
        f.Add("material", &Props::material);
    }
    // NOX_META only adds metadata — the component itself isn't listed
    NOX_META(Props) {
        r.Meta(&Props::mesh).Asset(AssetType::Mesh);
        r.Meta(&Props::texture).Asset(AssetType::Texture);
        r.Meta(&Props::material).Asset(AssetType::Material);
    }
} // namespace render_system_test

TEST_SUITE("SceneAssets") {

    TEST_CASE("EnsureLoaded requests every mesh and material, and a material brings its texture") {
        World w;
        const AssetID mesh     = AssetID::Generate();
        const AssetID texture  = AssetID::Generate();
        const AssetID material = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMesh(w.dir.root, mesh));
        REQUIRE(TestFiles::WriteCookedTexture(w.dir.root, texture));
        REQUIRE(TestFiles::WriteCookedMaterial(w.dir.root, material, texture));

        const EntityID e = w.scene.CreateEntity("E");
        w.scene.SetMesh(e, mesh);
        w.scene.SetMaterial(e, material);

        SceneAssets::EnsureLoaded(&w.scene, &w.materials, &w.meshes, &w.textures);
        CHECK(w.renderer.meshUploads == 0); // nothing loaded yet — only requested
        CHECK(w.meshes.Get(mesh) == INVALID_MESH);
        CHECK(w.materials.Get(material) == nullptr);

        // The editor's frame order: meshes, materials (which request their
        // textures), then textures
        w.meshes.FlushPending(&w.renderer);
        w.materials.FlushPending(&w.textures);
        w.textures.FlushPending(&w.renderer);
        CHECK(w.meshes.Get(mesh) != INVALID_MESH);
        CHECK(w.materials.Get(material) != nullptr);
        CHECK(w.textures.Get(texture) != INVALID_TEXTURE);

        w.Draw();
        CHECK(w.renderer.draws.size() == 1);
    }

    TEST_CASE("EnsureLoaded again doesn't reload what is already loaded") {
        World w;
        const AssetID mesh = w.LoadedMesh();
        w.scene.SetMesh(w.scene.CreateEntity("E"), mesh);
        const uint32_t uploads = w.renderer.meshUploads;

        SceneAssets::EnsureLoaded(&w.scene, &w.materials, &w.meshes, &w.textures);
        w.meshes.FlushPending(&w.renderer);
        CHECK(w.renderer.meshUploads == uploads);
    }

    TEST_CASE("A missing asset stays registered and loads once it exists") {
        World w;
        const AssetID mesh = AssetID::Generate();
        w.scene.SetMesh(w.scene.CreateEntity("E"), mesh);

        SceneAssets::EnsureLoaded(&w.scene, &w.materials, &w.meshes, &w.textures);
        w.meshes.FlushPending(&w.renderer); // not cooked yet
        CHECK(w.meshes.Get(mesh) == INVALID_MESH);

        REQUIRE(TestFiles::WriteCookedMesh(w.dir.root, mesh)); // the watcher cooks it
        w.meshes.MarkStale(mesh);                               // EVENT_ASSET_ADDED
        w.meshes.FlushPending(&w.renderer);
        CHECK(w.meshes.Get(mesh) != INVALID_MESH);
    }

    TEST_CASE("EnsureLoaded routes every AssetID field by its asset type, game components included") {
        World             w;
        ComponentRegistry registry;
        w.scene.Init();
        w.scene.RegisterComponents(registry);

        ValidationError      error;
        const ComponentInfo* info = BuildComponentInfo<render_system_test::Props>(error);
        REQUIRE(info != nullptr);
        REQUIRE(registry.Register(info, ComponentOwner::Game) == RegisterResult::Ok);
        w.scene.SetComponentRegistry(&registry);

        const EntityID e     = w.scene.CreateEntity("E");
        auto*          props = static_cast<render_system_test::Props*>(w.scene.AddComponent(e, *info));
        REQUIRE(props != nullptr);
        props->mesh     = AssetID::Generate();
        props->texture  = AssetID::Generate();
        props->material = AssetID::Generate();

        SceneAssets::EnsureLoaded(&w.scene, &w.materials, &w.meshes, &w.textures);
        CHECK(w.meshes.Count() == 1);
        CHECK(w.textures.Count() == 1);
        CHECK(w.materials.Count() == 1);
    }
}