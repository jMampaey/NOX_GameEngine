#include <doctest/doctest.h>
#include "render_system.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "component_registry.hpp"
#include "lighting.hpp"
#include "math.hpp"
#include "mesh_registry.hpp"
#include "material_registry.hpp"
#include "texture_registry.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstring>
#include <string>
#include <vector>

// -- Lights in the scene (roadmap: Lighting, step 4) ------------------------
// nox.DirectionalLight, nox.PointLight and nox.Environment: their reflection,
// RenderSystem::CollectLighting turning them into world-space SceneLighting,
// RenderSystem::Draw handing that to the renderer, and scene files.
// The directional light's shadow fields are tested in test_shadow_settings.cpp.

namespace {

    bool Near(const float a, const float b) { return a == doctest::Approx(b).epsilon(1e-4); }
    bool Near(const vec3& a, const vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

    // A scene with the engine components registered, like the editor's
    struct LitScene {
        SceneManager      scene;
        ComponentRegistry registry;

        LitScene() {
            scene.Init();
            scene.RegisterComponents(registry);
            scene.SetComponentRegistry(&registry);
        }

        template <typename T>
        T& Add(const EntityID e) {
            T* component = scene.Add<T>(e);
            REQUIRE(component != nullptr);
            return *component;
        }

        RenderSystem::LightingCounts Collect(SceneLighting& out) {
            return RenderSystem::CollectLighting(&scene, &points, &out);
        }

        std::vector<PointLight> points;
    };

} // namespace

TEST_SUITE("Light components") {

    TEST_CASE("The three components are registered engine components with their fields") {
        LitScene s;

        struct Expected {
            const char*     name;
            ComponentTypeID id;
            uint32_t        size;
            uint32_t        fields;
        };
        const Expected expected[] = {
            // colour, intensity + castShadows, depthBias, normalBias (Shadows, step 2)
            {"nox.DirectionalLight", ComponentID<DirectionalLightComponent>(), sizeof(DirectionalLightDesc), 5},
            {"nox.PointLight", ComponentID<PointLightComponent>(), sizeof(PointLightDesc), 3},
            // sky, ground, ambient, exposure + environmentMap, iblIntensity, skyIntensity,
            // rotation, showSky (HDR environment maps, step 3)
            {"nox.Environment", ComponentID<EnvironmentComponent>(), sizeof(EnvironmentDesc), 9},
        };
        for (const Expected& e : expected) {
            CAPTURE(e.name);
            const ComponentInfo* info = s.registry.Find(e.name);
            REQUIRE(info != nullptr);
            CHECK(info->id == e.id); // the name in lighting.hpp
            CHECK(info->size == e.size);
            CHECK(info->fieldCount == e.fields);
            CHECK(s.registry.IsOwnedBy(info->id, ComponentOwner::Engine));
        }
    }

    TEST_CASE("Colours are colour pickers, intensities and ranges are limited") {
        LitScene s;
        const ComponentInfo* directional = s.registry.Find("nox.DirectionalLight");
        const ComponentInfo* point       = s.registry.Find("nox.PointLight");
        const ComponentInfo* environment = s.registry.Find("nox.Environment");
        REQUIRE(directional != nullptr);
        REQUIRE(point != nullptr);
        REQUIRE(environment != nullptr);

        CHECK((FindField(*directional, "color")->flags & FieldFlags::Color) != 0);
        CHECK((FindField(*point, "color")->flags & FieldFlags::Color) != 0);
        CHECK((FindField(*environment, "skyColor")->flags & FieldFlags::Color) != 0);
        CHECK((FindField(*environment, "groundColor")->flags & FieldFlags::Color) != 0);

        CHECK(FindField(*directional, "intensity")->hasRange);
        CHECK(FindField(*point, "intensity")->hasRange);
        const FieldInfo* range = FindField(*point, "range");
        REQUIRE(range != nullptr);
        CHECK(range->hasRange);
        CHECK(range->rangeMin > 0.f); // a zero range would light nothing
        CHECK(FindField(*environment, "exposure")->hasRange);
    }

    TEST_CASE("Defaults: white lights, a sensible environment, 0 EV") {
        // Tuned for the ACES tonemap at 0 EV: sun 1, point light 2, ambient 0.3
        const DirectionalLightDesc directional;
        CHECK(directional.color == 0xFFFFFFFF);
        CHECK(directional.intensity == 1.f);

        const PointLightDesc point;
        CHECK(point.range == 10.f);
        CHECK(point.intensity == 2.f);

        const EnvironmentDesc environment;
        CHECK(environment.exposure == 0.f);
        CHECK(environment.ambientIntensity == doctest::Approx(0.3f));
        // Packed R in the low byte: sky (140, 166, 204), ground (64, 56, 51)
        CHECK((environment.skyColor & 0xFF) == 140);
        CHECK(((environment.skyColor >> 8) & 0xFF) == 166);
        CHECK(((environment.skyColor >> 16) & 0xFF) == 204);
        CHECK((environment.groundColor & 0xFF) == 64);
        CHECK(((environment.groundColor >> 8) & 0xFF) == 56);
        CHECK(((environment.groundColor >> 16) & 0xFF) == 51);
    }
}

TEST_SUITE("CollectLighting") {

    TEST_CASE("An empty scene: no lights and the default environment") {
        LitScene      s;
        SceneLighting lighting;
        lighting.hasDirectional = true; // must be reset
        const RenderSystem::LightingCounts counts = s.Collect(lighting);

        CHECK_FALSE(lighting.hasDirectional);
        CHECK(lighting.pointLightCount == 0);
        CHECK(lighting.skyColor == EnvironmentDesc{}.skyColor);
        CHECK(lighting.groundColor == EnvironmentDesc{}.groundColor);
        CHECK(lighting.ambientIntensity == EnvironmentDesc{}.ambientIntensity);
        CHECK(lighting.ambientIntensity == doctest::Approx(0.3f)); // a scene without nox.Environment
        CHECK(lighting.exposure == 0.f);
        CHECK(counts.directionalLights == 0);
        CHECK(counts.pointLights == 0);
        CHECK(counts.environments == 0);
    }

    TEST_CASE("A directional light shines along its entity's -Z axis") {
        LitScene       s;
        const EntityID sun = s.scene.CreateEntity("Sun");
        auto&          light = s.Add<DirectionalLightComponent>(sun);
        light.color          = 0xFF80C0FF;
        light.intensity      = 2.5f;

        SceneLighting lighting;
        s.Collect(lighting);
        REQUIRE(lighting.hasDirectional);
        CHECK(Near(lighting.directionalDirection, {0.f, 0.f, -1.f})); // unrotated: down -Z
        CHECK(lighting.directionalColor == 0xFF80C0FF);
        CHECK(lighting.directionalIntensity == 2.5f);

        // Pitched down 90 degrees: straight down
        s.scene.SetLocalRotation(sun, {-90.f, 0.f, 0.f});
        s.Collect(lighting);
        CHECK(Near(lighting.directionalDirection, {0.f, -1.f, 0.f}));

        // Scale doesn't change the direction, and it stays a unit vector
        s.scene.SetLocalScale(sun, {3.f, 3.f, 3.f});
        s.Collect(lighting);
        CHECK(Near(lighting.directionalDirection, {0.f, -1.f, 0.f}));
    }

    TEST_CASE("The direction follows the parent's rotation") {
        LitScene       s;
        const EntityID parent = s.scene.CreateEntity("Pivot");
        const EntityID sun    = s.scene.CreateEntity("Sun");
        s.scene.SetParent(sun, parent);
        s.scene.SetLocalRotation(parent, {0.f, 90.f, 0.f});
        s.Add<DirectionalLightComponent>(sun);

        SceneLighting lighting;
        s.Collect(lighting);
        mat4 world;
        s.scene.GetWorldTransform(sun, &world);
        const vec3 expected = Math::Normalize(vec3{-world.m[2][0], -world.m[2][1], -world.m[2][2]});
        CHECK(Near(lighting.directionalDirection, expected));
        CHECK_FALSE(Near(lighting.directionalDirection, {0.f, 0.f, -1.f})); // really rotated
    }

    TEST_CASE("With several directional lights the lowest EntityID wins") {
        LitScene       s;
        const EntityID a = s.scene.CreateEntity("A");
        const EntityID b = s.scene.CreateEntity("B");
        s.Add<DirectionalLightComponent>(b).intensity = 7.f;
        s.Add<DirectionalLightComponent>(a).intensity = 1.f; // added second, still the lower ID

        SceneLighting                      lighting;
        const RenderSystem::LightingCounts counts = s.Collect(lighting);
        CHECK(counts.directionalLights == 2);
        CHECK(lighting.directionalIntensity == (a < b ? 1.f : 7.f));
    }

    TEST_CASE("Point lights: world positions, values, every one of them") {
        LitScene       s;
        const EntityID room  = s.scene.CreateEntity("Room");
        const EntityID lamp  = s.scene.CreateEntity("Lamp");
        const EntityID torch = s.scene.CreateEntity("Torch");
        s.scene.SetParent(lamp, room);
        s.scene.SetLocalPosition(room, {10.f, 0.f, 0.f});
        s.scene.SetLocalPosition(lamp, {0.f, 3.f, 0.f});
        s.scene.SetLocalPosition(torch, {-2.f, 1.f, 5.f});

        auto& lampLight     = s.Add<PointLightComponent>(lamp);
        lampLight.color     = 0xFF2080FF;
        lampLight.intensity = 8.f;
        lampLight.range     = 6.f;
        s.Add<PointLightComponent>(torch);

        SceneLighting                      lighting;
        const RenderSystem::LightingCounts counts = s.Collect(lighting);
        CHECK(counts.pointLights == 2);
        REQUIRE(lighting.pointLightCount == 2);
        REQUIRE(lighting.pointLights == s.points.data()); // points into the caller's storage

        const PointLight& first  = lighting.pointLights[lamp < torch ? 0 : 1]; // EntityID order
        const PointLight& second = lighting.pointLights[lamp < torch ? 1 : 0];
        CHECK(Near(first.position, {10.f, 3.f, 0.f})); // through the parent
        CHECK(first.color == 0xFF2080FF);
        CHECK(first.intensity == 8.f);
        CHECK(first.range == 6.f);
        CHECK(Near(second.position, {-2.f, 1.f, 5.f}));
        CHECK(second.range == PointLightDesc{}.range);
    }

    TEST_CASE("The environment comes from the lowest EntityID with one") {
        LitScene       s;
        const EntityID a = s.scene.CreateEntity("A");
        const EntityID b = s.scene.CreateEntity("B");
        auto&          envA = s.Add<EnvironmentComponent>(a);
        envA.skyColor         = 0xFF0000FF;
        envA.groundColor      = 0xFF00FF00;
        envA.ambientIntensity = 2.f;
        envA.exposure         = -1.5f;
        s.Add<EnvironmentComponent>(b).exposure = 4.f;

        SceneLighting                      lighting;
        const RenderSystem::LightingCounts counts = s.Collect(lighting);
        CHECK(counts.environments == 2);
        const bool aWins = a < b;
        CHECK(lighting.exposure == (aWins ? -1.5f : 4.f));
        if (aWins) {
            CHECK(lighting.skyColor == 0xFF0000FF);
            CHECK(lighting.groundColor == 0xFF00FF00);
            CHECK(lighting.ambientIntensity == 2.f);
        }
    }

    TEST_CASE("Removing a light removes it from the lighting") {
        LitScene       s;
        const EntityID e = s.scene.CreateEntity("Lamp");
        s.Add<PointLightComponent>(e);
        SceneLighting lighting;
        s.Collect(lighting);
        CHECK(lighting.pointLightCount == 1);

        REQUIRE(s.scene.Remove<PointLightComponent>(e));
        s.Collect(lighting);
        CHECK(lighting.pointLightCount == 0);
        CHECK(lighting.pointLights == nullptr);
    }

    TEST_CASE("Null scene or output is safe") {
        std::vector<PointLight> points;
        SceneLighting           lighting;
        lighting.hasDirectional = true;
        RenderSystem::CollectLighting(nullptr, &points, &lighting);
        CHECK_FALSE(lighting.hasDirectional); // reset to the defaults
        RenderSystem::CollectLighting(nullptr, &points, nullptr);

        // Without point-light storage the rest is still collected
        LitScene s;
        s.Add<DirectionalLightComponent>(s.scene.CreateEntity("Sun"));
        s.Add<PointLightComponent>(s.scene.CreateEntity("Lamp"));
        const RenderSystem::LightingCounts counts = RenderSystem::CollectLighting(&s.scene, nullptr, &lighting);
        CHECK(lighting.hasDirectional);
        CHECK(lighting.pointLightCount == 0);
        CHECK(counts.pointLights == 1);
    }
}

TEST_SUITE("RenderSystem lighting") {

    TEST_CASE("Draw sets the scene's lighting once per call, before drawing") {
        TestFiles::ScratchDir dir{"lighting_draw"};
        LitScene              s;
        MeshRegistry          meshes;
        RecordingRenderer     renderer;
        meshes.Init(dir.root.c_str());

        const EntityID sun = s.scene.CreateEntity("Sun");
        s.Add<DirectionalLightComponent>(sun).intensity = 4.f;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        s.scene.SetLocalPosition(lamp, {1.f, 2.f, 3.f});
        s.Add<PointLightComponent>(lamp);
        s.Add<EnvironmentComponent>(s.scene.CreateEntity("Env")).exposure = 1.f;

        RenderSystem::Draw(&s.scene, &meshes, nullptr, nullptr, &renderer);
        CHECK(renderer.lightingCalls == 1);
        CHECK(renderer.lighting.hasDirectional);
        CHECK(renderer.lighting.directionalIntensity == 4.f);
        CHECK(renderer.lighting.exposure == 1.f);
        REQUIRE(renderer.lighting.pointLightCount == 1);
        CHECK(Near(renderer.lighting.pointLights[0].position, {1.f, 2.f, 3.f}));

        // A second view: lighting set again
        RenderSystem::Draw(&s.scene, &meshes, nullptr, nullptr, &renderer);
        CHECK(renderer.lightingCalls == 2);
    }

    TEST_CASE("A scene without lights still sets the default lighting") {
        TestFiles::ScratchDir dir{"lighting_draw_empty"};
        LitScene              s;
        MeshRegistry          meshes;
        RecordingRenderer     renderer;
        meshes.Init(dir.root.c_str());

        RenderSystem::Draw(&s.scene, &meshes, nullptr, nullptr, &renderer);
        CHECK(renderer.lightingCalls == 1);
        CHECK_FALSE(renderer.lighting.hasDirectional);
        CHECK(renderer.lighting.pointLightCount == 0);
        CHECK(renderer.lighting.exposure == 0.f);
    }
}

TEST_SUITE("Light components - scene files") {

    TEST_CASE("Lights and the environment are saved and load back") {
        LitScene       s;
        const EntityID sun = s.scene.CreateEntity("Sun");
        auto&          directional = s.Add<DirectionalLightComponent>(sun);
        directional.color          = 0xFF4080C0;
        directional.intensity      = 6.f;

        const EntityID lamp  = s.scene.CreateEntity("Lamp");
        auto&          point = s.Add<PointLightComponent>(lamp);
        point.intensity      = 12.f;
        point.range          = 3.5f;

        const EntityID env         = s.scene.CreateEntity("Environment");
        auto&          environment = s.Add<EnvironmentComponent>(env);
        environment.exposure       = -2.f;
        environment.groundColor    = 0xFF102030;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &s.scene).ok);
        CHECK(text.find("nox.DirectionalLight") != std::string::npos);
        CHECK(text.find("nox.PointLight") != std::string::npos);
        CHECK(text.find("nox.Environment") != std::string::npos);

        const SceneResult loaded = SceneSerializer::LoadFromString(text.data(), text.size(), &s.scene);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);

        const auto* sunBack = s.scene.Get<DirectionalLightComponent>(s.scene.FindEntityByName("Sun"));
        REQUIRE(sunBack != nullptr);
        CHECK(sunBack->color == 0xFF4080C0);
        CHECK(sunBack->intensity == 6.f);

        const auto* lampBack = s.scene.Get<PointLightComponent>(s.scene.FindEntityByName("Lamp"));
        REQUIRE(lampBack != nullptr);
        CHECK(lampBack->intensity == 12.f);
        CHECK(lampBack->range == 3.5f);

        const auto* envBack = s.scene.Get<EnvironmentComponent>(s.scene.FindEntityByName("Environment"));
        REQUIRE(envBack != nullptr);
        CHECK(envBack->exposure == -2.f);
        CHECK(envBack->groundColor == 0xFF102030);
        CHECK(envBack->skyColor == EnvironmentDesc{}.skyColor);
    }
}

// ── Editor warnings (Lighting, step 6) ─────────────────────────────────────

TEST_SUITE("Lighting warnings") {
    using RenderSystem::LightingCounts;
    using RenderSystem::LightingWarningTracker;

    LightingCounts Counts(const uint32_t directional, const uint32_t environments) {
        LightingCounts counts;
        counts.directionalLights = directional;
        counts.environments      = environments;
        return counts;
    }

    TEST_CASE("One of each, or none, is fine") {
        LightingWarningTracker tracker;
        CHECK(tracker.Update(Counts(0, 0)) == 0);
        CHECK(tracker.Update(Counts(1, 1)) == 0);
        CHECK(tracker.Active() == 0);
    }

    TEST_CASE("A second directional light warns once, not every frame") {
        LightingWarningTracker tracker;
        tracker.Update(Counts(1, 1));
        CHECK(tracker.Update(Counts(2, 1)) == RenderSystem::kSeveralDirectionalLights);
        CHECK(tracker.Update(Counts(2, 1)) == 0);
        CHECK(tracker.Update(Counts(3, 1)) == 0); // a third: still the same problem
        CHECK(tracker.Active() == RenderSystem::kSeveralDirectionalLights);
    }

    TEST_CASE("Fixing the problem re-arms the warning") {
        LightingWarningTracker tracker;
        tracker.Update(Counts(2, 1));
        CHECK(tracker.Update(Counts(1, 1)) == 0);
        CHECK(tracker.Active() == 0);
        CHECK(tracker.Update(Counts(2, 1)) == RenderSystem::kSeveralDirectionalLights);
    }

    TEST_CASE("Both problems are reported separately") {
        LightingWarningTracker tracker;
        CHECK(tracker.Update(Counts(1, 2)) == RenderSystem::kSeveralEnvironments);
        CHECK(tracker.Update(Counts(2, 2)) == RenderSystem::kSeveralDirectionalLights); // only the new one
        CHECK(tracker.Update(Counts(2, 3)) == 0);
        CHECK(tracker.Active() == (RenderSystem::kSeveralDirectionalLights | RenderSystem::kSeveralEnvironments));
    }

    TEST_CASE("Reset reports a problem that was already there (a newly opened scene)") {
        LightingWarningTracker tracker;
        tracker.Update(Counts(2, 1));
        tracker.Reset();
        CHECK(tracker.Active() == 0);
        CHECK(tracker.Update(Counts(2, 1)) == RenderSystem::kSeveralDirectionalLights);
    }

    TEST_CASE("CollectLighting counts feed the tracker") {
        LitScene s;
        s.Add<DirectionalLightComponent>(s.scene.CreateEntity("Sun A"));
        s.Add<DirectionalLightComponent>(s.scene.CreateEntity("Sun B"));
        s.Add<EnvironmentComponent>(s.scene.CreateEntity("Environment"));

        SceneLighting          lighting;
        LightingWarningTracker tracker;
        CHECK(tracker.Update(s.Collect(lighting)) == RenderSystem::kSeveralDirectionalLights);
    }
}