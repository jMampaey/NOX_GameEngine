#include <doctest/doctest.h>
#include "component_registry.hpp"
#include "lighting.hpp"
#include "mesh_component.hpp"
#include "mesh_registry.hpp"
#include "project_settings.hpp"
#include "render_system.hpp"
#include "rendering_settings_sync.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

// ── Shadow data (roadmap: Shadows, step 2) ─────────────────────────────────
// Everything the shadow pass will read, before the renderer uses it:
// ShadowSettings and its clamping, the project's rendering settings, how the
// hosts and the editor's RenderingSettingsSync apply them, the directional
// light's castShadows and biases reaching SceneLighting, and nox.Mesh's
// castShadows reaching DrawMesh. Scene and settings files are checked too.

namespace {

    struct Fixture {
        SettingsRegistry settings;
        Fixture() { settings.RegisterAll(); }
    };

    struct ShadowScene {
        SceneManager      scene;
        ComponentRegistry registry;

        ShadowScene() {
            scene.Init();
            scene.RegisterComponents(registry);
            scene.SetComponentRegistry(&registry);
        }
    };

} // namespace

TEST_SUITE("Shadow settings") {

    TEST_CASE("Defaults: on, 3 cascades of 2048, 60 m, lambda 0.7, PCF 3x3") {
        const ShadowSettings s;
        CHECK(s.enabled);
        CHECK(s.cascadeCount == 3);
        CHECK(s.resolution == 2048);
        CHECK(s.maxDistance == 60.f);
        CHECK(s.splitLambda == doctest::Approx(0.7f));
        CHECK(s.filter == ShadowFilter::PCF3x3);
        CHECK(s.Clamped() == s); // the defaults are valid
    }

    TEST_CASE("Clamped keeps the cascade count in 1..4") {
        ShadowSettings s;
        s.cascadeCount = 0;
        CHECK(s.Clamped().cascadeCount == 1);
        s.cascadeCount = 9;
        CHECK(s.Clamped().cascadeCount == 4);
        s.cascadeCount = 2;
        CHECK(s.Clamped().cascadeCount == 2);
    }

    TEST_CASE("Clamped rounds the resolution down to a power of two in 512..4096") {
        ShadowSettings s;
        struct Case {
            uint32_t in, out;
        };
        for (const Case c : {Case{512, 512}, Case{1024, 1024}, Case{4096, 4096}, Case{3000, 2048}, Case{1500, 1024},
                             Case{100, 512}, Case{0, 512}, Case{8192, 4096}, Case{5000, 4096}}) {
            CAPTURE(c.in);
            s.resolution = c.in;
            CHECK(s.Clamped().resolution == c.out);
        }
    }

    TEST_CASE("Clamped limits distance and lambda, and replaces NaN with the defaults") {
        ShadowSettings s;
        s.maxDistance = 0.f;
        s.splitLambda = -1.f;
        CHECK(s.Clamped().maxDistance == 1.f);
        CHECK(s.Clamped().splitLambda == 0.f);

        s.maxDistance = 5000.f;
        s.splitLambda = 3.f;
        CHECK(s.Clamped().maxDistance == 1000.f);
        CHECK(s.Clamped().splitLambda == 1.f);

        s.maxDistance = std::numeric_limits<float>::quiet_NaN();
        s.splitLambda = std::numeric_limits<float>::quiet_NaN();
        CHECK(s.Clamped().maxDistance == 60.f);
        CHECK(s.Clamped().splitLambda == doctest::Approx(0.7f));
    }

    TEST_CASE("Clamped turns an unknown filter into PCF 3x3, and keeps enabled") {
        ShadowSettings s;
        s.enabled = false;
        s.filter  = static_cast<ShadowFilter>(17);
        const ShadowSettings c = s.Clamped();
        CHECK(c.filter == ShadowFilter::PCF3x3);
        CHECK_FALSE(c.enabled);

        s.filter = ShadowFilter::Hard;
        CHECK(s.Clamped().filter == ShadowFilter::Hard);
        s.filter = ShadowFilter::PCF5x5;
        CHECK(s.Clamped().filter == ShadowFilter::PCF5x5);
    }

    TEST_CASE("A renderer without shadows reports the defaults") {
        // IRenderer's default implementation, which RecordingRenderer overrides:
        // check the base through a fresh RecordingRenderer that was never set
        const RecordingRenderer renderer;
        CHECK(renderer.GetShadowSettings() == ShadowSettings{});
        CHECK(renderer.shadowSettingsCalls == 0);
    }
}

TEST_SUITE("Shadow settings - project") {

    TEST_CASE("The rendering settings default to the ShadowSettings defaults") {
        Fixture f;
        const auto& rendering = f.settings.Get<ProjectRenderingSettings>();
        CHECK(rendering.shadows);
        CHECK(ProjectSettings::ShadowSettingsFrom(rendering) == ShadowSettings{});
    }

    TEST_CASE("Ranges on the numbers, and everything but the switch hidden when shadows are off") {
        Fixture f;
        const SettingsEntry* entry = f.settings.Find("settings.Project.Rendering");
        REQUIRE(entry != nullptr);
        REQUIRE(entry->info != nullptr);
        const ComponentInfo& info = *entry->info;

        ProjectRenderingSettings off;
        off.shadows = false;
        ProjectRenderingSettings on;

        const FieldInfo* toggle = FindField(info, "shadows");
        REQUIRE(toggle != nullptr);
        CHECK(IsFieldActive(*toggle, &off));

        for (const char* name : {"shadowCascades", "shadowResolution", "shadowDistance", "shadowSplitLambda"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(info, name);
            REQUIRE(field != nullptr);
            CHECK(field->hasRange);
            CHECK(IsFieldActive(*field, &on));
            CHECK_FALSE(IsFieldActive(*field, &off));
        }
        const FieldInfo* filter = FindField(info, "shadowFilter");
        REQUIRE(filter != nullptr);
        CHECK(filter->type == FieldType::Enum);
        CHECK(std::strcmp(filter->enumInfo->names[2], "PCF5x5") == 0);
        CHECK_FALSE(IsFieldActive(*filter, &off));
    }

    TEST_CASE("Shadow settings round-trip through a project file, the filter by name") {
        Fixture f;
        auto& rendering             = f.settings.Get<ProjectRenderingSettings>();
        rendering.shadowCascades    = 2;
        rendering.shadowResolution  = 1024;
        rendering.shadowDistance    = 35.f;
        rendering.shadowSplitLambda = 0.5f;
        rendering.shadowFilter      = ShadowFilter::PCF5x5;
        const std::string text      = SettingsFile::SaveToString(f.settings, SettingsScope::Project);
        CHECK(text.find("\"PCF5x5\"") != std::string::npos);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::Project).warnings == 0);
        const auto& back = g.settings.Get<ProjectRenderingSettings>();
        CHECK(back.shadows);
        CHECK(back.shadowCascades == 2);
        CHECK(back.shadowResolution == 1024);
        CHECK(back.shadowDistance == 35.f);
        CHECK(back.shadowSplitLambda == 0.5f);
        CHECK(back.shadowFilter == ShadowFilter::PCF5x5);
    }

    TEST_CASE("Shadows switched off round-trip") {
        Fixture f;
        f.settings.Get<ProjectRenderingSettings>().shadows = false;
        const std::string text = SettingsFile::SaveToString(f.settings, SettingsScope::Project);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::Project).warnings == 0);
        CHECK_FALSE(g.settings.Get<ProjectRenderingSettings>().shadows);
    }

    TEST_CASE("A project file from before shadows keeps them on at the defaults") {
        Fixture f;
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "project", "settings": {
            "settings.Project.Rendering": { "depthPrepass": false } } })";
        CHECK(SettingsFile::LoadFromString(text, std::strlen(text), f.settings, SettingsScope::Project).warnings == 0);
        const auto& rendering = f.settings.Get<ProjectRenderingSettings>();
        CHECK_FALSE(rendering.depthPrepass);
        CHECK(ProjectSettings::ShadowSettingsFrom(rendering) == ShadowSettings{});
    }

    TEST_CASE("ShadowSettingsFrom copies every field, unclamped") {
        ProjectRenderingSettings rendering;
        rendering.shadows           = false;
        rendering.shadowCascades    = 7; // the renderer clamps, not this
        rendering.shadowResolution  = 512;
        rendering.shadowDistance    = 12.f;
        rendering.shadowSplitLambda = 0.25f;
        rendering.shadowFilter      = ShadowFilter::Hard;

        const ShadowSettings s = ProjectSettings::ShadowSettingsFrom(rendering);
        CHECK_FALSE(s.enabled);
        CHECK(s.cascadeCount == 7);
        CHECK(s.resolution == 512);
        CHECK(s.maxDistance == 12.f);
        CHECK(s.splitLambda == 0.25f);
        CHECK(s.filter == ShadowFilter::Hard);
    }

    TEST_CASE("ApplyRendering sets the prepass and the shadows") {
        RecordingRenderer        renderer;
        ProjectRenderingSettings rendering;
        rendering.shadowCascades = 4;
        rendering.shadowFilter   = ShadowFilter::Hard;
        ProjectSettings::ApplyRendering(rendering, &renderer);
        CHECK(renderer.depthPrepassCalls == 1);
        CHECK(renderer.shadowSettingsCalls == 1);
        CHECK(renderer.GetShadowSettings().cascadeCount == 4);
        CHECK(renderer.GetShadowSettings().filter == ShadowFilter::Hard);

        rendering.shadowCascades = 0; // clamped by the renderer
        ProjectSettings::ApplyRendering(rendering, &renderer);
        CHECK(renderer.GetShadowSettings().cascadeCount == 1);
    }
}

TEST_SUITE("Shadow settings - sync") {

    TEST_CASE("The first Tick applies the prepass and the shadows") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        rendering.shadowDistance = 25.f;
        sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepassCalls == 1);
        CHECK(renderer.shadowSettingsCalls == 1);
        CHECK(renderer.GetShadowSettings().maxDistance == 25.f);

        for (int frame = 0; frame < 5; ++frame) sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepassCalls == 1);
        CHECK(renderer.shadowSettingsCalls == 1);
    }

    TEST_CASE("Editing a shadow setting re-applies only the shadows") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        sync.Tick(rendering, &renderer);
        renderer.SetDepthPrepass(false); // the Performance panel's override

        rendering.shadowFilter = ShadowFilter::PCF5x5;
        sync.Tick(rendering, &renderer);
        CHECK(renderer.shadowSettingsCalls == 2);
        CHECK(renderer.GetShadowSettings().filter == ShadowFilter::PCF5x5);
        CHECK(renderer.depthPrepassCalls == 2); // first Tick + the override, not re-applied
        CHECK_FALSE(renderer.depthPrepass);
    }

    TEST_CASE("Editing the prepass re-applies only the prepass") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        sync.Tick(rendering, &renderer);

        ShadowSettings overridden = renderer.GetShadowSettings();
        overridden.enabled        = false;
        renderer.SetShadowSettings(overridden); // a direct override (step 5)

        rendering.depthPrepass = false;
        sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepassCalls == 2);
        CHECK(renderer.shadowSettingsCalls == 2); // first Tick + the override only
        CHECK_FALSE(renderer.GetShadowSettings().enabled);
    }

    TEST_CASE("Reset applies both again") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        sync.Tick(rendering, &renderer);
        sync.Reset();
        sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepassCalls == 2);
        CHECK(renderer.shadowSettingsCalls == 2);
    }

    TEST_CASE("A null renderer does nothing, and the first real one gets both") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        rendering.shadows = false;
        sync.Tick(rendering, nullptr);
        sync.Tick(rendering, &renderer);
        CHECK(renderer.shadowSettingsCalls == 1);
        CHECK_FALSE(renderer.GetShadowSettings().enabled);
    }
}

TEST_SUITE("Shadow data - lights") {

    TEST_CASE("nox.DirectionalLight: castShadows on, biases 0..10 and hidden when it casts none") {
        ShadowScene          s;
        const ComponentInfo* info = s.registry.Find("nox.DirectionalLight");
        REQUIRE(info != nullptr);

        const DirectionalLightDesc defaults;
        CHECK(defaults.castShadows);
        CHECK(defaults.depthBias == 1.f);
        CHECK(defaults.normalBias == 1.f);

        const FieldInfo* cast = FindField(*info, "castShadows");
        REQUIRE(cast != nullptr);
        CHECK(cast->type == FieldType::Bool);

        DirectionalLightDesc none;
        none.castShadows = false;
        for (const char* name : {"depthBias", "normalBias"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(*info, name);
            REQUIRE(field != nullptr);
            CHECK(field->hasRange);
            CHECK(field->rangeMin == 0.f);
            CHECK(field->rangeMax == 10.f);
            CHECK(IsFieldActive(*field, &defaults));
            CHECK_FALSE(IsFieldActive(*field, &none));
        }
    }

    TEST_CASE("CollectLighting copies castShadows and the biases") {
        ShadowScene             s;
        std::vector<PointLight> points;
        auto* light = s.scene.Add<DirectionalLightComponent>(s.scene.CreateEntity("Sun"));
        REQUIRE(light != nullptr);
        light->depthBias  = 2.5f;
        light->normalBias = 0.5f;

        SceneLighting lighting;
        RenderSystem::CollectLighting(&s.scene, &points, &lighting);
        CHECK(lighting.directionalCastShadows);
        CHECK(lighting.shadowDepthBias == 2.5f);
        CHECK(lighting.shadowNormalBias == 0.5f);

        light->castShadows = false;
        RenderSystem::CollectLighting(&s.scene, &points, &lighting);
        CHECK_FALSE(lighting.directionalCastShadows);
    }

    TEST_CASE("No directional light: no shadows, default biases") {
        ShadowScene             s;
        std::vector<PointLight> points;
        SceneLighting           lighting;
        lighting.directionalCastShadows = true; // must be reset
        lighting.shadowDepthBias        = 9.f;
        RenderSystem::CollectLighting(&s.scene, &points, &lighting);
        CHECK_FALSE(lighting.directionalCastShadows);
        CHECK(lighting.shadowDepthBias == DirectionalLightDesc{}.depthBias);
        CHECK(lighting.shadowNormalBias == DirectionalLightDesc{}.normalBias);
    }
}

TEST_SUITE("Shadow data - meshes") {

    TEST_CASE("Draw passes nox.Mesh's castShadows to DrawMesh") {
        TestFiles::ScratchDir dir{"shadow_mesh_draw"};
        ShadowScene           s;
        MeshRegistry          meshes;
        RecordingRenderer     renderer;
        meshes.Init(dir.root.c_str());

        const AssetID mesh = AssetID::Generate();
        REQUIRE(TestFiles::WriteCookedMesh(dir.root, mesh));
        meshes.Request(mesh);
        meshes.FlushPending(&renderer);
        REQUIRE(meshes.Get(mesh) != INVALID_MESH);

        const EntityID caster   = s.scene.CreateEntity("Caster");
        const EntityID noCaster = s.scene.CreateEntity("NoCaster");
        s.scene.SetMesh(caster, mesh);
        s.scene.SetMesh(noCaster, mesh);
        auto* component = s.scene.Get<MeshComponent>(noCaster);
        REQUIRE(component != nullptr);
        component->castShadows = false;

        RenderSystem::Draw(&s.scene, &meshes, nullptr, nullptr, &renderer);
        REQUIRE(renderer.draws.size() == 2);
        uint32_t casting = 0;
        for (const auto& draw : renderer.draws)
            if (draw.castShadows) ++casting;
        CHECK(casting == 1);

        meshes.Shutdown(&renderer);
    }

    TEST_CASE("SetMesh on a mesh that casts no shadow keeps that choice") {
        ShadowScene    s;
        const EntityID e = s.scene.CreateEntity("E");
        s.scene.SetMesh(e, AssetID::Generate());
        s.scene.Get<MeshComponent>(e)->castShadows = false;
        s.scene.SetMesh(e, AssetID::Generate()); // a different mesh
        REQUIRE(s.scene.Get<MeshComponent>(e) != nullptr);
        CHECK_FALSE(s.scene.Get<MeshComponent>(e)->castShadows);
    }
}

TEST_SUITE("Shadow data - scene files") {

    TEST_CASE("castShadows and the biases round-trip") {
        ShadowScene    s;
        const EntityID sun   = s.scene.CreateEntity("Sun");
        auto*          light = s.scene.Add<DirectionalLightComponent>(sun);
        light->castShadows   = false;
        light->depthBias     = 3.f; // hidden while castShadows is off: not saved
        const EntityID rock  = s.scene.CreateEntity("Rock");
        s.scene.SetMesh(rock, AssetID::Generate());
        s.scene.Get<MeshComponent>(rock)->castShadows = false;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &s.scene).ok);
        CHECK(text.find("castShadows") != std::string::npos);

        const SceneResult loaded = SceneSerializer::LoadFromString(text.data(), text.size(), &s.scene);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        const auto* sunBack = s.scene.Get<DirectionalLightComponent>(s.scene.FindEntityByName("Sun"));
        REQUIRE(sunBack != nullptr);
        CHECK_FALSE(sunBack->castShadows);
        CHECK(sunBack->depthBias == DirectionalLightDesc{}.depthBias); // not saved, so the default
        const auto* rockBack = s.scene.Get<MeshComponent>(s.scene.FindEntityByName("Rock"));
        REQUIRE(rockBack != nullptr);
        CHECK_FALSE(rockBack->castShadows);
    }

    TEST_CASE("A scene saved before shadows loads with them on") {
        // Save with the defaults, then remove every castShadows / bias key:
        // what a scene from before step 2 looks like
        ShadowScene    s;
        const EntityID sun = s.scene.CreateEntity("Sun");
        s.scene.Add<DirectionalLightComponent>(sun)->intensity = 2.f;
        s.scene.SetMesh(s.scene.CreateEntity("Rock"), AssetID::Generate());

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &s.scene).ok);
        auto stripKey = [&text](const char* key) {
            const std::string quoted = std::string("\"") + key + "\"";
            for (size_t at = text.find(quoted); at != std::string::npos; at = text.find(quoted)) {
                // From the key to just past the value's trailing comma, or back to the previous comma
                size_t end = text.find_first_of(",}", at);
                REQUIRE(end != std::string::npos);
                if (text[end] == ',') {
                    text.erase(at, end + 1 - at);
                } else {
                    const size_t comma = text.rfind(',', at);
                    REQUIRE(comma != std::string::npos);
                    text.erase(comma, end - comma);
                }
            }
        };
        for (const char* key : {"castShadows", "depthBias", "normalBias"}) stripKey(key);
        REQUIRE(text.find("castShadows") == std::string::npos);

        const SceneResult loaded = SceneSerializer::LoadFromString(text.data(), text.size(), &s.scene);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        const auto* sunBack = s.scene.Get<DirectionalLightComponent>(s.scene.FindEntityByName("Sun"));
        REQUIRE(sunBack != nullptr);
        CHECK(sunBack->intensity == 2.f);
        CHECK(sunBack->castShadows);
        CHECK(sunBack->depthBias == 1.f);
        CHECK(sunBack->normalBias == 1.f);
        const auto* rockBack = s.scene.Get<MeshComponent>(s.scene.FindEntityByName("Rock"));
        REQUIRE(rockBack != nullptr);
        CHECK(rockBack->castShadows);
    }
}