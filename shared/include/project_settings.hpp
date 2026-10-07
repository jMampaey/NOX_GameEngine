#pragma once

#include "settings.hpp"
#include "types.hpp"

#include <string>

// ── Project settings (Phase 21, Step 5; moved here in Phase 22) ────────────
//
// Settings of the game itself, in game/project.noxproject — committed and
// shared, unlike user settings. The editor edits them in Edit > Project
// Settings… and saves them on purpose (Save, Ctrl+S), like a scene or a
// material, never automatically. game.exe reads the same file through the
// same SettingsFile code.
//
// NOX_SETTINGS registers per module, so every executable that includes this
// header (editor, game.exe, the tests) registers these types with its own
// SettingsRegistry::RegisterAll. game.dll doesn't include it (Decision F).

constexpr uint32_t kProjectPathSize = 260;

struct ProjectGeneralSettings {
    // Relative to the content root, '/' separators: game/assets in the editor,
    // the packaged game's folder in game.exe. Opened at startup when the
    // editor has no last scene of its own, and always by game.exe.
    char startupScene[kProjectPathSize] = "scenes/default.noxscene";
};
NOX_SETTINGS(ProjectGeneralSettings, "settings.Project.General", Project, "Project/General", startupScene)
NOX_META(ProjectGeneralSettings) {
    r.Meta(&ProjectGeneralSettings::startupScene).Tooltip("Scene file to open first, relative to game/assets");
}

struct ProjectPhysicsSettings {
    vec3     gravity  = {0.f, -9.8f, 0.f}; // m/s²
    uint32_t stepRate = 60;                // fixed physics steps per second
};
NOX_SETTINGS(ProjectPhysicsSettings, "settings.Project.Physics", Project, "Project/Physics", gravity, stepRate)
NOX_META(ProjectPhysicsSettings) {
    r.Meta(&ProjectPhysicsSettings::gravity).Range(-1000.f, 1000.f).Tooltip("Applied when Play starts and while playing");
    r.Meta(&ProjectPhysicsSettings::stepRate).Range(10.f, 1000.f)
        .Tooltip("Physics updates per second, independent of the frame rate");
}

struct ProjectWindowSettings {
    char     title[64]  = "Nox Game";
    uint32_t width      = 1280;
    uint32_t height     = 720;
    bool     fullscreen = false;
};
NOX_SETTINGS(ProjectWindowSettings, "settings.Project.Window", Project, "Project/Game Window", title, width, height,
             fullscreen)
NOX_META(ProjectWindowSettings) {
    r.Meta(&ProjectWindowSettings::title).Tooltip("Window title of the standalone game");
    r.Meta(&ProjectWindowSettings::width).Range(320.f, 7680.f);
    r.Meta(&ProjectWindowSettings::height).Range(240.f, 4320.f);
    r.Meta(&ProjectWindowSettings::fullscreen).Tooltip("Borderless full screen in the standalone game");
}

namespace ProjectSettings {

    // The startup scene as a full path under contentRoot (game/assets in the
    // editor, the packaged game's folder in game.exe), or empty if the
    // setting is empty
    std::string StartupScenePath(const SettingsRegistry& settings, const std::string& contentRoot);

} // namespace ProjectSettings
