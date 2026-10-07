#include <doctest/doctest.h>
#include "project_settings.hpp"
#include "user_settings.hpp"

#include <cstdio>
#include <algorithm>
#include <cstring>
#include <string>

// ── Project settings (Phase 21, Step 5) ────────────────────────────────────

namespace {
struct Fixture {
    SettingsRegistry settings;
    Fixture() { settings.RegisterAll(); }
};
} // namespace

TEST_SUITE("ProjectSettings") {

    TEST_CASE("Registered in the Project scope with the old defaults") {
        Fixture f;
        for (const char* name : {"settings.Project.General", "settings.Project.Physics", "settings.Project.Window"}) {
            CAPTURE(name);
            const SettingsEntry* entry = f.settings.Find(name);
            REQUIRE(entry != nullptr);
            CHECK(entry->scope == SettingsScope::Project);
        }
        CHECK(std::string(f.settings.Get<ProjectGeneralSettings>().startupScene) == "scenes/default.noxscene");
        CHECK(f.settings.Get<ProjectPhysicsSettings>().gravity.y == -9.8f); // what main.cpp passed to physics
        CHECK(f.settings.Get<ProjectPhysicsSettings>().stepRate == 60u);
    }

    TEST_CASE("The startup scene resolves under the asset root - empty stays empty") {
        Fixture f;
        CHECK(ProjectSettings::StartupScenePath(f.settings, "C:/nox/game/assets") ==
              "C:/nox/game/assets/scenes/default.noxscene");
        std::memset(f.settings.Get<ProjectGeneralSettings>().startupScene, 0, kProjectPathSize);
        CHECK(ProjectSettings::StartupScenePath(f.settings, "C:/nox/game/assets").empty());
    }

    TEST_CASE("Round trip - a project file never contains user settings") {
        Fixture f;
        f.settings.Get<ProjectPhysicsSettings>().stepRate = 120;
        std::snprintf(f.settings.Get<ProjectWindowSettings>().title, 64, "%s", "Hack & Slash");
        const std::string text = SettingsFile::SaveToString(f.settings, SettingsScope::Project);
        CHECK(text.find("settings.Editor") == std::string::npos);
        CHECK(text.find(R"("scope": "project")") != std::string::npos);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::Project).warnings == 0);
        CHECK(g.settings.Get<ProjectPhysicsSettings>().stepRate == 120u);
        CHECK(std::string(g.settings.Get<ProjectWindowSettings>().title) == "Hack & Slash");
    }

    TEST_CASE("Out-of-range values fall back to their defaults") {
        Fixture f;
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "project", "settings": {
            "settings.Project.Physics": { "stepRate": 5 }, "settings.Project.Window": { "width": 10 } } })";
        CHECK(SettingsFile::LoadFromString(text, std::strlen(text), f.settings, SettingsScope::Project).warnings == 2);
        CHECK(f.settings.Get<ProjectPhysicsSettings>().stepRate == 60u);
        CHECK(f.settings.Get<ProjectWindowSettings>().width == 1280u);
    }

    TEST_CASE("Changed-since-saved tracking (what drives the '*')") {
        Fixture f;
        SettingsAutosave saved(SettingsScope::Project);
        saved.MarkSaved(f.settings);
        CHECK_FALSE(saved.HasUnsaved(f.settings));
        f.settings.Get<ProjectPhysicsSettings>().gravity.y = -20.f;
        CHECK(saved.HasUnsaved(f.settings));
        f.settings.Get<ProjectPhysicsSettings>().gravity.y = -9.8f; // back: clean again
        CHECK_FALSE(saved.HasUnsaved(f.settings));
    }

    TEST_CASE("Project settings show in the Project Settings window, not in Preferences") {
        Fixture f;
        const auto project = UserSettings::WindowCategories(f.settings, SettingsScope::Project);
        // Other test files register Project-scope test types too: check by name, not by count
        auto has = [&](const char* c) { return std::find(project.begin(), project.end(), c) != project.end(); };
        CHECK(has("Project"));
        CHECK(has("Project/General"));
        CHECK(has("Project/Physics"));
        CHECK(has("Project/Game Window"));
        for (const std::string& c : UserSettings::WindowCategories(f.settings, SettingsScope::User))
            CHECK(c.rfind("Project", 0) != 0);
    }
}
