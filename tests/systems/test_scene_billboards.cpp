#include <doctest/doctest.h>
#include "billboards.hpp"
#include "billboard_icons.hpp"
#include "component_registry.hpp"
#include "editor_icons.hpp"
#include "editor_camera.hpp"
#include "math.hpp"
#include "lighting.hpp"
#include "scene_manager.hpp"
#include "support/stub_renderer.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

// ── Scene view billboards (roadmap: Editor billboards & light gizmos, step 3)
// Which entities get an icon, which icon and category, where it goes, and
// how they become DrawBillboards items.

using namespace nox::editor;
namespace Icons = nox::editor::EditorIcons;

namespace {
    // A scene with the engine components registered, like the editor's
    struct BillboardScene {
        SceneManager      scene;
        ComponentRegistry registry;

        BillboardScene() {
            scene.Init();
            scene.RegisterComponents(registry);
            scene.SetComponentRegistry(&registry);
        }

        void Add(const EntityID e, const char* component) {
            const ComponentInfo* info = registry.Find(component);
            REQUIRE(info != nullptr);
            REQUIRE(scene.AddComponent(e, *info) != nullptr);
        }

        std::vector<EntityBillboard> Collect(const BillboardFilter& filter = {}) {
            std::vector<EntityBillboard> out;
            Billboards::Collect(&scene, filter, out);
            return out;
        }
    };

    ComponentInfo Info(const char* name, const char* icon) {
        ComponentInfo info;
        info.name = name;
        info.id   = HashComponentName(name);
        info.icon = icon;
        return info;
    }

    bool Same(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }

    const EntityBillboard* Find(const std::vector<EntityBillboard>& list, const EntityID e) {
        for (const EntityBillboard& b : list)
            if (b.entity == e) return &b;
        return nullptr;
    }

    std::vector<uint8_t> LoadLucide() {
        const std::filesystem::path path = std::filesystem::path(NOX_EDITOR_RESOURCE_DIR) / "fonts" / "lucide.ttf";
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
}

TEST_SUITE("Scene billboards") {

    TEST_CASE("Classify: lights, cameras and other components qualify") {
        const ComponentInfo transform = Info("nox.Transform", "move-3d");
        const ComponentInfo point     = Info("nox.PointLight", "lightbulb");
        const ComponentInfo camera    = Info("nox.Camera", "video");
        const ComponentInfo health    = Info("game.Health", "heart");

        const char*       icon     = nullptr;
        BillboardCategory category = BillboardCategory::Other;

        const ComponentInfo* lamp[] = {&transform, &point};
        REQUIRE(Billboards::Classify(lamp, 2, &icon, &category));
        CHECK(category == BillboardCategory::Light);
        CHECK(Same(icon, Icons::ByName("lightbulb")));

        const ComponentInfo* cam[] = {&transform, &camera};
        REQUIRE(Billboards::Classify(cam, 2, &icon, &category));
        CHECK(category == BillboardCategory::Camera);
        CHECK(Same(icon, Icons::ByName("video")));

        const ComponentInfo* spawner[] = {&transform, &health};
        REQUIRE(Billboards::Classify(spawner, 2, &icon, &category));
        CHECK(category == BillboardCategory::Other);
        CHECK(Same(icon, Icons::ByName("heart")));
    }

    TEST_CASE("Classify: a camera with a light is a camera") {
        const ComponentInfo point  = Info("nox.PointLight", "lightbulb");
        const ComponentInfo camera = Info("nox.Camera", "video");
        const ComponentInfo* both[] = {&point, &camera};
        BillboardCategory    category = BillboardCategory::Other;
        REQUIRE(Billboards::Classify(both, 2, nullptr, &category));
        CHECK(category == BillboardCategory::Camera);
    }

    TEST_CASE("Classify: meshes, plain empties and nothing don't qualify") {
        const ComponentInfo transform = Info("nox.Transform", "move-3d");
        const ComponentInfo mesh      = Info("nox.Mesh", "box");
        const ComponentInfo point     = Info("nox.PointLight", "lightbulb");

        const ComponentInfo* lampWithMesh[] = {&transform, &mesh, &point};
        CHECK_FALSE(Billboards::Classify(lampWithMesh, 3, nullptr, nullptr));

        const ComponentInfo* empty[] = {&transform};
        CHECK_FALSE(Billboards::Classify(empty, 1, nullptr, nullptr));

        const ComponentInfo* unresolved[] = {&transform, nullptr}; // a type mid-reload
        CHECK_FALSE(Billboards::Classify(unresolved, 2, nullptr, nullptr));

        CHECK_FALSE(Billboards::Classify(nullptr, 0, nullptr, nullptr));
    }

    TEST_CASE("Filters hide whole categories") {
        BillboardFilter filter;
        CHECK(filter.Shows(BillboardCategory::Light));
        CHECK(filter.Shows(BillboardCategory::Camera));
        CHECK(filter.Shows(BillboardCategory::Other));
        filter.cameras = false;
        CHECK_FALSE(filter.Shows(BillboardCategory::Camera));
        CHECK(filter.Shows(BillboardCategory::Light));
    }

    TEST_CASE("Collect: which entities of a real scene get an icon") {
        BillboardScene s;
        const EntityID sun    = s.scene.CreateEntity("Sun");
        const EntityID lamp   = s.scene.CreateEntity("Lamp");
        const EntityID cam    = s.scene.CreateEntity("Camera");
        const EntityID env    = s.scene.CreateEntity("Environment");
        const EntityID crate  = s.scene.CreateEntity("Crate");
        const EntityID empty  = s.scene.CreateEntity("Empty");
        s.Add(sun, "nox.DirectionalLight");
        s.Add(lamp, "nox.PointLight");
        s.Add(cam, "nox.Camera");
        s.Add(env, "nox.Environment");
        s.Add(crate, "nox.Mesh");       // a mesh component, even one with no mesh asset yet
        s.Add(crate, "nox.PointLight"); // a glowing crate: its mesh is visible already

        const std::vector<EntityBillboard> all = s.Collect();
        CHECK(all.size() == 4);
        REQUIRE(Find(all, sun) != nullptr);
        CHECK(Find(all, sun)->category == BillboardCategory::Light);
        CHECK(Same(Find(all, sun)->icon, Icons::ByName("sun")));
        REQUIRE(Find(all, lamp) != nullptr);
        CHECK(Find(all, lamp)->category == BillboardCategory::Light);
        REQUIRE(Find(all, cam) != nullptr);
        CHECK(Find(all, cam)->category == BillboardCategory::Camera);
        CHECK(Find(all, env) != nullptr);
        CHECK(Find(all, crate) == nullptr);
        CHECK(Find(all, empty) == nullptr);

        // In EntityID order, whatever order the scene lists them in
        for (size_t i = 1; i < all.size(); ++i) CHECK(all[i - 1].entity < all[i].entity);
    }

    TEST_CASE("Collect: category filters") {
        BillboardScene s;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        const EntityID cam  = s.scene.CreateEntity("Camera");
        s.Add(lamp, "nox.PointLight");
        s.Add(cam, "nox.Camera");

        BillboardFilter noLights;
        noLights.lights = false;
        const std::vector<EntityBillboard> cameras = s.Collect(noLights);
        REQUIRE(cameras.size() == 1);
        CHECK(cameras[0].entity == cam);

        BillboardFilter none;
        none.lights = none.cameras = none.other = false;
        CHECK(s.Collect(none).empty());
    }

    TEST_CASE("Collect: children sit at their world position") {
        BillboardScene s;
        const EntityID room = s.scene.CreateEntity("Room");
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        s.scene.SetParent(lamp, room);
        s.scene.SetLocalPosition(room, {10.f, 0.f, -2.f});
        s.scene.SetLocalPosition(lamp, {0.f, 3.f, 0.f});
        s.Add(lamp, "nox.PointLight");

        const std::vector<EntityBillboard> all = s.Collect();
        REQUIRE(all.size() == 1); // the room is a plain empty
        CHECK(all[0].position.x == doctest::Approx(10.f));
        CHECK(all[0].position.y == doctest::Approx(3.f));
        CHECK(all[0].position.z == doctest::Approx(-2.f));
    }

    TEST_CASE("Collect: no scene or no registry gives nothing") {
        std::vector<EntityBillboard> out(3);
        Billboards::Collect(nullptr, {}, out);
        CHECK(out.empty());

        SceneManager scene;
        scene.Init();
        scene.CreateEntity("Lonely");
        Billboards::Collect(&scene, {}, out);
        CHECK(out.empty());
    }

    TEST_CASE("Renderer items: atlas cells, size, selection tint") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        BillboardScene s;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        const EntityID cam  = s.scene.CreateEntity("Camera");
        s.Add(lamp, "nox.PointLight");
        s.Add(cam, "nox.Camera");

        RecordingRenderer  renderer;
        BillboardIconAtlas atlas;
        REQUIRE(atlas.Build(&renderer, ttf.data(), ttf.size(), BillboardCodepoints(s.registry), 32.f));

        const std::vector<EntityBillboard> billboards = s.Collect();
        std::vector<Billboard>             items;
        Billboards::ToRendererItems(billboards, atlas, 40.f, cam, items);
        REQUIRE(items.size() == 2);

        for (size_t i = 0; i < items.size(); ++i) {
            vec4 expected;
            REQUIRE(atlas.UvFor(billboards[i].icon, &expected));
            CHECK(items[i].uvRect == expected);
            CHECK(items[i].sizePixels == 40.f);
            CHECK(items[i].position == billboards[i].position);
            CHECK(items[i].tint == (billboards[i].entity == cam ? Billboards::kSelectedTint : Billboards::kTint));
        }
    }

    TEST_CASE("Renderer items: an icon the atlas lacks uses the fallback, and no atlas gives no items") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        RecordingRenderer  renderer;
        BillboardIconAtlas atlas;
        // Only the fallback is baked
        REQUIRE(atlas.Build(&renderer, ttf.data(), ttf.size(), {Icons::CodepointOf(Icons::Entity)}, 32.f));

        EntityBillboard lamp;
        lamp.entity = 1;
        lamp.icon   = Icons::ByName("lightbulb");
        std::vector<Billboard> items;
        Billboards::ToRendererItems({lamp}, atlas, 32.f, INVALID_ENTITY, items);
        REQUIRE(items.size() == 1);
        vec4 fallback;
        REQUIRE(atlas.UvFor(Icons::Entity, &fallback));
        CHECK(items[0].uvRect == fallback);

        const BillboardIconAtlas empty;
        Billboards::ToRendererItems({lamp}, empty, 32.f, INVALID_ENTITY, items);
        CHECK(items.empty());
    }
}

// ── Picking billboards (step 4) ────────────────────────────────────────────
// The editor camera's projection with an identity view: the camera at the
// origin looking down +Z (view space is left-handed, D3D style), so a point
// on the +Z axis lands in the centre and one on -Z is behind the camera.

TEST_SUITE("Billboard picking") {

    constexpr float kWidth  = 800.f;
    constexpr float kHeight = 600.f;

    mat4 Proj() { return EditorCamera::GetProjMatrix(kWidth / kHeight); }

    EntityBillboard At(const EntityID e, const vec3& p) {
        EntityBillboard b;
        b.entity   = e;
        b.position = p;
        b.icon     = Icons::Entity;
        return b;
    }

    TEST_CASE("A point ahead projects to the centre pixel, one behind doesn't project") {
        const mat4 viewProj = Math::MatMul(Math::Identity(), Proj());
        float x = 0.f, y = 0.f, depth = 0.f;
        REQUIRE(Billboards::ProjectToPixel({0.f, 0.f, 5.f}, viewProj, kWidth, kHeight, &x, &y, &depth));
        CHECK(x == 400.f);
        CHECK(y == 300.f);
        CHECK(depth > 0.f);
        CHECK_FALSE(Billboards::ProjectToPixel({0.f, 0.f, -5.f}, viewProj, kWidth, kHeight, &x, &y, &depth));
    }

    TEST_CASE("A click inside the drawn square hits, just outside misses") {
        const std::vector<EntityBillboard> list = {At(7, {0.f, 0.f, 5.f})};
        const mat4 view = Math::Identity();
        // 32 px: x from 384 up to (not including) 416
        CHECK(Billboards::PickAt(list, 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == 7);
        CHECK(Billboards::PickAt(list, 384.f, 284.f, view, Proj(), kWidth, kHeight, 32.f) == 7);
        CHECK(Billboards::PickAt(list, 415.5f, 315.5f, view, Proj(), kWidth, kHeight, 32.f) == 7);
        CHECK(Billboards::PickAt(list, 416.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == INVALID_ENTITY);
        CHECK(Billboards::PickAt(list, 383.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == INVALID_ENTITY);
        // A bigger icon is a bigger target
        CHECK(Billboards::PickAt(list, 420.f, 300.f, view, Proj(), kWidth, kHeight, 48.f) == 7);
    }

    TEST_CASE("Overlapping icons: the nearest one wins, whatever the order") {
        const mat4 view = Math::Identity();
        const std::vector<EntityBillboard> farFirst  = {At(1, {0.f, 0.f, 20.f}), At(2, {0.f, 0.f, 4.f})};
        const std::vector<EntityBillboard> nearFirst = {At(2, {0.f, 0.f, 4.f}), At(1, {0.f, 0.f, 20.f})};
        float depth = 0.f;
        CHECK(Billboards::PickAt(farFirst, 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f, &depth) == 2);
        CHECK(depth == doctest::Approx(4.f).epsilon(0.01));
        CHECK(Billboards::PickAt(nearFirst, 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == 2);
    }

    TEST_CASE("Icons behind the camera, an empty list or an empty view pick nothing") {
        const mat4 view = Math::Identity();
        const std::vector<EntityBillboard> behind = {At(3, {0.f, 0.f, -5.f})};
        CHECK(Billboards::PickAt(behind, 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == INVALID_ENTITY);
        CHECK(Billboards::PickAt({}, 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == INVALID_ENTITY);
        const std::vector<EntityBillboard> ahead = {At(3, {0.f, 0.f, 5.f})};
        CHECK(Billboards::PickAt(ahead, 0.f, 0.f, view, Proj(), 0.f, 0.f, 32.f) == INVALID_ENTITY);
    }

    TEST_CASE("Hidden categories can't be picked: Collect leaves them out") {
        BillboardScene s;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        s.scene.SetLocalPosition(lamp, {0.f, 0.f, 5.f});
        s.Add(lamp, "nox.PointLight");

        const mat4 view = Math::Identity();
        CHECK(Billboards::PickAt(s.Collect(), 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) == lamp);

        BillboardFilter noLights;
        noLights.lights = false;
        CHECK(Billboards::PickAt(s.Collect(noLights), 400.f, 300.f, view, Proj(), kWidth, kHeight, 32.f) ==
              INVALID_ENTITY);
    }
}