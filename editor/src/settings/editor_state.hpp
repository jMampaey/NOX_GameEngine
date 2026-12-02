#pragma once

#include "settings.hpp"
#include "types.hpp"

#include <functional>
#include <string>

class EditorCamera;

// ── Editor state (Phase 21, Step 3) ────────────────────────────────────────
//
// Where this checkout's editor was left: the open scene, the editor camera
// per scene, the Content Browser's folder and tile size, each view's view
// mode. Stored in <repo>/.nox/editor_state.json (SettingsScope::EditorState,
// .gitignore'd); the dock layout is ImGui's own .nox/imgui.ini next to it.
//
// Settings structs have no arrays, so the camera history is ten fixed slots
// (scene0..9, position0..9, angles0..9), most recent first — 30 fields, just
// under kMaxComponentFields. EditorState:: below is the only code that
// touches the slots, by field name through reflection. Hidden: never shown
// in the settings window.

constexpr uint32_t kMaxPath = 260;

struct EditorSessionState {
    char     lastScene[kMaxPath]     = {}; // absolute, '/' separators; empty = none
    char     contentFolder[kMaxPath] = {}; // relative to the asset source root; empty = root
    float    tileSize                = 80.f; // at 100% scaling
    uint32_t sceneViewMode           = 0; // ViewMode of the Scene view (view_mode.hpp); bad values read as Lit
    uint32_t gameViewMode            = 0; // ViewMode of the Game view
};
NOX_SETTINGS(EditorSessionState, "settings.EditorState.Session", EditorState, "Editor State",
             lastScene, contentFolder, tileSize, sceneViewMode, gameViewMode)
NOX_META(EditorSessionState) {
    r.Meta(&EditorSessionState::lastScene).Hidden();
    r.Meta(&EditorSessionState::contentFolder).Hidden();
    r.Meta(&EditorSessionState::tileSize).Range(48.f, 160.f).Hidden();
    r.Meta(&EditorSessionState::sceneViewMode).Hidden();
    r.Meta(&EditorSessionState::gameViewMode).Hidden();
}

struct EditorCameraHistory {
    char scene0[kMaxPath] = {};
    vec3 position0 = {};
    vec3 angles0   = {}; // yaw, pitch, 0 (degrees)
    char scene1[kMaxPath] = {};
    vec3 position1 = {};
    vec3 angles1   = {}; // yaw, pitch, 0 (degrees)
    char scene2[kMaxPath] = {};
    vec3 position2 = {};
    vec3 angles2   = {}; // yaw, pitch, 0 (degrees)
    char scene3[kMaxPath] = {};
    vec3 position3 = {};
    vec3 angles3   = {}; // yaw, pitch, 0 (degrees)
    char scene4[kMaxPath] = {};
    vec3 position4 = {};
    vec3 angles4   = {}; // yaw, pitch, 0 (degrees)
    char scene5[kMaxPath] = {};
    vec3 position5 = {};
    vec3 angles5   = {}; // yaw, pitch, 0 (degrees)
    char scene6[kMaxPath] = {};
    vec3 position6 = {};
    vec3 angles6   = {}; // yaw, pitch, 0 (degrees)
    char scene7[kMaxPath] = {};
    vec3 position7 = {};
    vec3 angles7   = {}; // yaw, pitch, 0 (degrees)
    char scene8[kMaxPath] = {};
    vec3 position8 = {};
    vec3 angles8   = {}; // yaw, pitch, 0 (degrees)
    char scene9[kMaxPath] = {};
    vec3 position9 = {};
    vec3 angles9   = {}; // yaw, pitch, 0 (degrees)
};
NOX_SETTINGS(EditorCameraHistory, "settings.EditorState.Cameras", EditorState, "Editor State",
             scene0, position0, angles0, scene1, position1, angles1, scene2, position2, angles2, scene3, position3, angles3, scene4, position4, angles4, scene5, position5, angles5, scene6, position6, angles6, scene7, position7, angles7, scene8, position8, angles8, scene9, position9, angles9)
NOX_META(EditorCameraHistory) {
    r.Meta(&EditorCameraHistory::scene0).Hidden();
    r.Meta(&EditorCameraHistory::scene1).Hidden();
    r.Meta(&EditorCameraHistory::scene2).Hidden();
    r.Meta(&EditorCameraHistory::scene3).Hidden();
    r.Meta(&EditorCameraHistory::scene4).Hidden();
    r.Meta(&EditorCameraHistory::scene5).Hidden();
    r.Meta(&EditorCameraHistory::scene6).Hidden();
    r.Meta(&EditorCameraHistory::scene7).Hidden();
    r.Meta(&EditorCameraHistory::scene8).Hidden();
    r.Meta(&EditorCameraHistory::scene9).Hidden();
}

namespace EditorState {

    constexpr uint32_t kCameraSlots = 10;

    struct CameraPose {
        vec3  position = {};
        float yaw      = 0.f;
        float pitch    = 0.f;
    };

    // The form scene paths are stored and compared in: absolute,
    // lexically normal, '/' separators, lowercase (Windows paths)
    std::string NormalizePath(const std::string& path);

    // The remembered camera for a scene; false if there is none
    bool FindCamera(const SettingsRegistry& settings, const std::string& scenePath, CameraPose* out);

    // Remembers the camera for a scene as the most recent slot. A path that
    // doesn't fit (kMaxPath) or is empty is ignored; the oldest scene drops
    // out when all slots are used.
    void RememberCamera(SettingsRegistry& settings, const std::string& scenePath, const CameraPose& pose);

    CameraPose PoseOf(const EditorCamera& camera);
    void       Apply(const CameraPose& pose, EditorCamera& camera);

    // The scene to open at startup: the last one if it still exists, else
    // the fallback (the project's startup scene, Step 5), else empty.
    std::string StartupScene(const SettingsRegistry& settings, const std::string& fallback,
                             const std::function<bool(const std::string&)>& exists);

    // Sets the session's last scene (empty clears it; too long: cleared)
    void SetLastScene(SettingsRegistry& settings, const std::string& scenePath);
    void SetContentFolder(SettingsRegistry& settings, const std::string& folder);

} // namespace EditorState