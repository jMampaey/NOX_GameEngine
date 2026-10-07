#include <doctest/doctest.h>
#include "user_settings.hpp"
#include "editor_camera.hpp"

#include <cstring>

// ── User settings (Phase 21, Step 2) ───────────────────────────────────────

namespace {
struct Fixture {
    SettingsRegistry settings;
    Fixture() { settings.RegisterAll(); }
};
} // namespace

TEST_SUITE("UserSettings") {

    TEST_CASE("Defaults are the values that used to be hard-coded") {
        Fixture f;
        EditorCamera camera;
        const float  move = camera.moveSpeed, fast = camera.fastSpeed, sens = camera.mouseSensitivity;
        UserSettings::ApplyToCamera(f.settings, camera);
        CHECK(camera.moveSpeed == move);
        CHECK(camera.fastSpeed == fast);
        CHECK(camera.mouseSensitivity == sens);

        const auto& gizmo = f.settings.Get<EditorGizmoSettings>();
        CHECK(gizmo.translateSnap == 0.5f);
        CHECK(gizmo.rotateSnap == 15.f);
        CHECK(gizmo.scaleSnap == 0.1f);

        const OutlineStyle outline = UserSettings::OutlineFrom(f.settings);
        CHECK(outline.widthPixels == 2.f);
        CHECK(outline.hiddenAlpha == 0.35f);
        CHECK(outline.color.z == 1.f);
        CHECK(f.settings.Get<EditorThemeSettings>().uiScale == 1.f);
    }

    TEST_CASE("Every user settings type is registered in the User scope, with ranges on its fields") {
        Fixture f;
        for (const char* name : {"settings.Editor.Camera", "settings.Editor.Gizmo", "settings.Editor.Outline",
                                 "settings.Editor.Theme"}) {
            CAPTURE(name);
            const SettingsEntry* entry = f.settings.Find(name);
            REQUIRE(entry != nullptr);
            CHECK(entry->scope == SettingsScope::User);
        }
        CHECK(FindField(*f.settings.Find("settings.Editor.Camera")->info, "moveSpeed")->hasRange);
        CHECK((FindField(*f.settings.Find("settings.Editor.Outline")->info, "color")->flags & FieldFlags::Color) != 0);
    }

    TEST_CASE("Changed values reach the camera and outline") {
        Fixture f;
        f.settings.Get<EditorCameraSettings>().moveSpeed  = 12.f;
        f.settings.Get<EditorOutlineSettings>().widthPixels = 4.f;
        EditorCamera camera;
        UserSettings::ApplyToCamera(f.settings, camera);
        CHECK(camera.moveSpeed == 12.f);
        CHECK(UserSettings::OutlineFrom(f.settings).widthPixels == 4.f);
    }

    TEST_CASE("Round trip through the file format") {
        Fixture f;
        f.settings.Get<EditorGizmoSettings>().rotateSnap   = 45.f;
        f.settings.Get<EditorOutlineSettings>().color      = {1.f, 0.f, 0.f, 1.f};
        const std::string text = SettingsFile::SaveToString(f.settings, SettingsScope::User);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::User).warnings == 0);
        CHECK(g.settings.Get<EditorGizmoSettings>().rotateSnap == 45.f);
        CHECK(g.settings.Get<EditorOutlineSettings>().color.y == 0.f);
    }

    TEST_CASE("Out-of-range values in the file fall back to the default") {
        Fixture f;
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "user", "settings": {
            "settings.Editor.Camera": { "moveSpeed": -3.0 }, "settings.Editor.Theme": { "uiScale": 50.0 } } })";
        CHECK(SettingsFile::LoadFromString(text, std::strlen(text), f.settings, SettingsScope::User).warnings == 2);
        CHECK(f.settings.Get<EditorCameraSettings>().moveSpeed == 5.f);
        CHECK(f.settings.Get<EditorThemeSettings>().uiScale == 1.f);
    }

    TEST_CASE("A fast speed below the normal speed is rejected as a whole") {
        Fixture f;
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "user", "settings": {
            "settings.Editor.Camera": { "moveSpeed": 20.0, "fastSpeed": 10.0 } } })";
        CHECK(SettingsFile::LoadFromString(text, std::strlen(text), f.settings, SettingsScope::User).warnings == 1);
        CHECK(f.settings.Get<EditorCameraSettings>().moveSpeed == 5.f);
    }
}

TEST_SUITE("SettingsAutosave") {

    TEST_CASE("Nothing changed: never asks to save") {
        Fixture f;
        SettingsAutosave autosave(SettingsScope::User, 1.f);
        autosave.MarkSaved(f.settings);
        for (int i = 0; i < 100; ++i) CHECK_FALSE(autosave.Update(f.settings, 0.1f));
        CHECK_FALSE(autosave.HasUnsaved(f.settings));
    }

    TEST_CASE("A slider drag saves once, after it has been still for the delay") {
        Fixture f;
        SettingsAutosave autosave(SettingsScope::User, 1.f);
        autosave.MarkSaved(f.settings);

        for (int i = 0; i < 30; ++i) { // dragging: a new value every frame
            f.settings.Get<EditorCameraSettings>().moveSpeed = 5.f + 0.1f * static_cast<float>(i);
            CHECK_FALSE(autosave.Update(f.settings, 0.1f));
        }
        CHECK(autosave.HasUnsaved(f.settings));
        int frames = 0;
        while (!autosave.Update(f.settings, 0.1f)) REQUIRE(++frames < 20);
        CHECK(frames >= 9); // ~1 s of stillness at 0.1 s per frame

        autosave.MarkSaved(f.settings);
        CHECK_FALSE(autosave.HasUnsaved(f.settings));
        CHECK_FALSE(autosave.Update(f.settings, 5.f));
    }

    TEST_CASE("Changing a value back before the delay needs no save - another scope is ignored") {
        Fixture f;
        SettingsAutosave autosave(SettingsScope::User, 1.f);
        autosave.MarkSaved(f.settings);
        f.settings.Get<EditorGizmoSettings>().scaleSnap = 0.25f;
        autosave.Update(f.settings, 0.1f);
        f.settings.Get<EditorGizmoSettings>().scaleSnap = 0.1f;
        for (int i = 0; i < 30; ++i) CHECK_FALSE(autosave.Update(f.settings, 0.1f));

        SettingsAutosave project(SettingsScope::Project, 1.f);
        project.MarkSaved(f.settings);
        f.settings.Get<EditorCameraSettings>().moveSpeed = 9.f;
        CHECK_FALSE(project.HasUnsaved(f.settings));
    }
}