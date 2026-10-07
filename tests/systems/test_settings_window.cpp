#include <doctest/doctest.h>
#include "user_settings.hpp"
#include "editor_state.hpp"

#include <algorithm>

// ── SettingsWindow (Phase 21, Step 4) ──────────────────────────────────────
// What the window lists. Drawing is ImGui and checked by hand.

TEST_SUITE("Settings window categories") {

    TEST_CASE("Preferences list the user categories with their parents - editor state never shows") {
        SettingsRegistry settings;
        settings.RegisterAll();
        const std::vector<std::string> categories = UserSettings::WindowCategories(settings, SettingsScope::User);
        auto has = [&](const char* c) { return std::find(categories.begin(), categories.end(), c) != categories.end(); };
        CHECK(has("Editor"));
        CHECK(has("Editor/Camera"));
        CHECK(has("Editor/Gizmo"));
        CHECK(has("Editor/Selection Outline"));
        CHECK(has("Editor/Appearance"));
        CHECK_FALSE(has("Editor State")); // all fields Hidden
        CHECK(std::is_sorted(categories.begin(), categories.end()));
        CHECK(categories.front() == "Editor"); // a parent before its children
    }

    TEST_CASE("Another scope shows none of the user settings") {
        SettingsRegistry settings;
        settings.RegisterAll();
        for (const std::string& c : UserSettings::WindowCategories(settings, SettingsScope::Project))
            CHECK(c.rfind("Editor", 0) != 0);
        SettingsRegistry empty;
        CHECK(UserSettings::WindowCategories(empty, SettingsScope::User).empty());
    }
}
