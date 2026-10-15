#include <doctest/doctest.h>
#include "user_settings.hpp"
#include "billboards.hpp"
#include "component_registry.hpp"
#include "lighting.hpp"
#include "mesh_registry.hpp"
#include "render_system.hpp"
#include "scene_manager.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstring>
#include <string>

// ── Billboard settings (roadmap: Editor billboards & light gizmos, step 6) ─
// EditorBillboardSettings as a user setting (defaults, ranges, the file
// round trip), the filter it gives the Scene view, and that nothing outside
// the Scene view draws billboards.

namespace {
    struct Settings {
        SettingsRegistry settings;
        Settings() { settings.RegisterAll(); }
        EditorBillboardSettings& Billboards() { return settings.Get<EditorBillboardSettings>(); }
    };
}

TEST_SUITE("Billboard settings") {

    TEST_CASE("A user setting under Editor/Billboards, with the agreed defaults") {
        Settings s;
        const SettingsEntry* entry = s.settings.Find("settings.Editor.Billboards");
        REQUIRE(entry != nullptr);
        CHECK(entry->scope == SettingsScope::User);
        CHECK(std::string(entry->category) == "Editor/Billboards");
        CHECK(UserSettings::ShowsInWindow(*entry, SettingsScope::User)); // in Preferences

        const EditorBillboardSettings defaults;
        CHECK(defaults.size == 32.f);
        CHECK(defaults.hiddenAlpha == doctest::Approx(0.35f));
        CHECK(defaults.showLights);
        CHECK(defaults.showCameras);
        CHECK(defaults.showOther);
        CHECK_FALSE(defaults.alwaysShowLightRanges);
    }

    TEST_CASE("Size and hidden alpha are limited, and the defaults are inside the limits") {
        Settings s;
        const SettingsEntry* entry = s.settings.Find("settings.Editor.Billboards");
        REQUIRE(entry != nullptr);

        const FieldInfo* size  = FindField(*entry->info, "size");
        const FieldInfo* alpha = FindField(*entry->info, "hiddenAlpha");
        REQUIRE(size != nullptr);
        REQUIRE(alpha != nullptr);
        CHECK(size->hasRange);
        CHECK(size->rangeMin > 0.f);
        CHECK(alpha->hasRange);
        CHECK(alpha->rangeMin == 0.f);
        CHECK(alpha->rangeMax == 1.f);

        ValidationError error;
        CHECK(ValidateComponent(*entry->info, entry->value, error));
    }

    TEST_CASE("Round trip through the user settings file") {
        Settings s;
        s.Billboards().size                  = 48.f;
        s.Billboards().hiddenAlpha           = 0.5f;
        s.Billboards().showCameras           = false;
        s.Billboards().alwaysShowLightRanges = true;
        const std::string text = SettingsFile::SaveToString(s.settings, SettingsScope::User);
        CHECK(text.find("alwaysShowLightRanges") != std::string::npos);

        Settings loaded;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), loaded.settings, SettingsScope::User).warnings ==
              0);
        CHECK(loaded.Billboards().size == 48.f);
        CHECK(loaded.Billboards().hiddenAlpha == 0.5f);
        CHECK(loaded.Billboards().showLights);
        CHECK_FALSE(loaded.Billboards().showCameras);
        CHECK(loaded.Billboards().showOther);
        CHECK(loaded.Billboards().alwaysShowLightRanges);
    }

    TEST_CASE("The Show switches become the Scene view's filter") {
        EditorBillboardSettings settings;
        settings.showLights = false;
        settings.showOther  = false;
        const nox::editor::BillboardFilter filter = UserSettings::BillboardFilterFrom(settings);
        CHECK_FALSE(filter.Shows(nox::editor::BillboardCategory::Light));
        CHECK(filter.Shows(nox::editor::BillboardCategory::Camera));
        CHECK_FALSE(filter.Shows(nox::editor::BillboardCategory::Other));
    }

    TEST_CASE("Drawing a scene the way the Game view and nox_game.exe do draws no billboards") {
        // Both draw through RenderSystem::Draw (+ debug draw); only the Scene
        // view's overlays call DrawBillboards
        TestFiles::ScratchDir dir{"billboard_settings_draw"};
        SceneManager          scene;
        ComponentRegistry     registry;
        scene.Init();
        scene.RegisterComponents(registry);
        scene.SetComponentRegistry(&registry);
        REQUIRE(scene.Add<PointLightComponent>(scene.CreateEntity("Lamp")) != nullptr);
        REQUIRE(scene.Add<DirectionalLightComponent>(scene.CreateEntity("Sun")) != nullptr);
        CameraDesc camera;
        scene.SetCamera(scene.CreateEntity("Camera"), &camera);

        MeshRegistry      meshes;
        RecordingRenderer renderer;
        meshes.Init(dir.root.c_str());
        RenderSystem::Draw(&scene, &meshes, nullptr, nullptr, &renderer);

        CHECK(renderer.lightingCalls == 1); // it did draw the scene
        CHECK(renderer.billboards.empty());
    }
}