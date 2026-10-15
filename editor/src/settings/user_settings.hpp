#pragma once

#include "settings.hpp"
#include "types.hpp"
#include "billboards.hpp" // BillboardFilter

#include <string>
#include <vector>

class EditorCamera;

// ── User settings (Phase 21, Step 2) ───────────────────────────────────────
//
// Per-person editor preferences, in %APPDATA%/Nox/user_settings.json (never
// in Git). The defaults are exactly the values that were hard-coded before.
// The settings are the source of truth: EditorUI copies them into the
// camera, gizmo and outline every frame, so an edit (Step 4's Preferences
// window) applies live without any change notifications.

struct EditorCameraSettings {
    float moveSpeed        = 5.f;   // units per second
    float fastSpeed        = 15.f;  // units per second with Shift
    float mouseSensitivity = 0.2f;  // degrees per pixel
};
NOX_SETTINGS(EditorCameraSettings, "settings.Editor.Camera", User, "Editor/Camera",
             moveSpeed, fastSpeed, mouseSensitivity)

struct EditorGizmoSettings {
    float translateSnap = 0.5f;  // units
    float rotateSnap    = 15.f;  // degrees
    float scaleSnap     = 0.1f;
};
NOX_SETTINGS(EditorGizmoSettings, "settings.Editor.Gizmo", User, "Editor/Gizmo",
             translateSnap, rotateSnap, scaleSnap)

struct EditorOutlineSettings {
    vec4  color       = {86.f / 255.f, 156.f / 255.f, 1.f, 1.f}; // theme accent
    float widthPixels = 2.f;    // at 100% scaling; multiplied by the DPI scale
    float hiddenAlpha = 0.35f;  // where the selection is behind other geometry
};
NOX_SETTINGS(EditorOutlineSettings, "settings.Editor.Outline", User, "Editor/Selection Outline",
             color, widthPixels, hiddenAlpha)

struct EditorThemeSettings {
    float uiScale = 1.f; // on top of the monitor's Windows scaling; applied at startup
};
NOX_SETTINGS(EditorThemeSettings, "settings.Editor.Theme", User, "Editor/Appearance", uiScale)

// Scene view billboards and gizmos (roadmap: Editor billboards, step 6).
// The Scene view's Show dropdown writes the four switches; size and hidden
// alpha are in Preferences. SceneViewPanel reads them every frame.
struct EditorBillboardSettings {
    float size                  = 32.f;  // icon pixels at 100% scaling; multiplied by the DPI scale
    float hiddenAlpha           = 0.35f; // opacity of icons behind other geometry
    bool  showLights            = true;
    bool  showCameras           = true;
    bool  showOther             = true;  // other mesh-less entities, e.g. game components on an empty
    bool  alwaysShowLightRanges = false; // every light's gizmo, not only the selected one's
};
NOX_SETTINGS(EditorBillboardSettings, "settings.Editor.Billboards", User, "Editor/Billboards",
             size, hiddenAlpha, showLights, showCameras, showOther, alwaysShowLightRanges)

NOX_META(EditorCameraSettings) {
    r.Meta(&EditorCameraSettings::moveSpeed).Range(0.1f, 500.f).Tooltip("Fly speed, units per second");
    r.Meta(&EditorCameraSettings::fastSpeed).Range(0.1f, 2000.f).Tooltip("Fly speed while holding Shift");
    r.Meta(&EditorCameraSettings::mouseSensitivity).Range(0.01f, 2.f).Tooltip("Degrees of rotation per pixel");
    r.Validate([](const EditorCameraSettings& s, ValidationError& error) {
        if (s.fastSpeed >= s.moveSpeed) return true;
        error.Set("the fast speed must be at least the normal speed");
        return false;
    });
}

NOX_META(EditorGizmoSettings) {
    r.Meta(&EditorGizmoSettings::translateSnap).Range(0.001f, 1000.f).Tooltip("Move step while holding Ctrl");
    r.Meta(&EditorGizmoSettings::rotateSnap).Range(0.1f, 180.f).Angle().Tooltip("Rotate step while holding Ctrl");
    r.Meta(&EditorGizmoSettings::scaleSnap).Range(0.001f, 10.f).Tooltip("Scale step while holding Ctrl");
}

NOX_META(EditorOutlineSettings) {
    r.Meta(&EditorOutlineSettings::color).Color().Range(0.f, 1.f);
    r.Meta(&EditorOutlineSettings::widthPixels).Range(0.5f, 10.f).Tooltip("At 100% Windows scaling");
    r.Meta(&EditorOutlineSettings::hiddenAlpha).Range(0.f, 1.f).Tooltip("Opacity where the selection is hidden");
}

NOX_META(EditorThemeSettings) {
    r.Meta(&EditorThemeSettings::uiScale).Range(0.5f, 3.f).Tooltip("Editor UI size; takes effect after a restart");
}

NOX_META(EditorBillboardSettings) {
    r.Meta(&EditorBillboardSettings::size).Range(16.f, 128.f).Tooltip("Icon size in pixels, at 100% Windows scaling");
    r.Meta(&EditorBillboardSettings::hiddenAlpha).Range(0.f, 1.f).Tooltip("Opacity of icons behind other geometry");
    r.Meta(&EditorBillboardSettings::showLights).Tooltip("Icons for directional lights, point lights and environments");
    r.Meta(&EditorBillboardSettings::showCameras).Tooltip("Icons for cameras");
    r.Meta(&EditorBillboardSettings::showOther).Tooltip("Icons for other entities without a mesh");
    r.Meta(&EditorBillboardSettings::alwaysShowLightRanges)
        .Tooltip("Draw every light's range and direction, not only the selected one's");
}

namespace UserSettings {

    // %APPDATA%/Nox/user_settings.json; empty if APPDATA isn't set (then
    // nothing is loaded or saved and the defaults are used)
    std::string DefaultPath();

    // Settings → editor objects. Cheap; called every frame.
    void ApplyToCamera(const SettingsRegistry& settings, EditorCamera& camera);
    OutlineStyle OutlineFrom(const SettingsRegistry& settings);
    nox::editor::BillboardFilter BillboardFilterFrom(const EditorBillboardSettings& settings);

    // The settings window (Phase 21, Step 4): a type shows if it is in the
    // scope and has at least one field that isn't Hidden
    bool ShowsInWindow(const SettingsEntry& entry, SettingsScope scope);

    // Category paths of the shown types plus every parent ("Editor" for
    // "Editor/Camera"), sorted: a parent always comes before its children
    std::vector<std::string> WindowCategories(const SettingsRegistry& settings, SettingsScope scope);

} // namespace UserSettings

// ── SettingsAutosave ───────────────────────────────────────────────────────
// Saves a scope shortly after it stops changing, so dragging a slider in the
// Preferences window writes the file once, not every frame. No ImGui, no
// files: Update says when to save, the caller saves.
class SettingsAutosave {
public:
    static constexpr float kDefaultDelay = 1.f; // seconds without a change

    explicit SettingsAutosave(SettingsScope scope, float delaySeconds = kDefaultDelay)
        : m_scope(scope), m_delay(delaySeconds) {}

    // Takes the current values as the saved state (after a load or a save)
    void MarkSaved(const SettingsRegistry& settings);

    // Once per frame. True when the values changed and have been stable for
    // the delay: save now, then call MarkSaved.
    bool Update(const SettingsRegistry& settings, float deltaSeconds);

    // Changed since the last MarkSaved (on exit: save without waiting)
    [[nodiscard]] bool HasUnsaved(const SettingsRegistry& settings) const;

private:
    [[nodiscard]] std::vector<unsigned char> Snapshot(const SettingsRegistry& settings) const;

    SettingsScope              m_scope;
    float                      m_delay;
    std::vector<unsigned char> m_saved;   // values at the last MarkSaved
    std::vector<unsigned char> m_last;    // values last frame
    float                      m_stable = 0.f;
};