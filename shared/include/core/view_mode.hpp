#pragma once

#include <cstdint>

/// @file
/// Debug view modes: what a view shows instead of (or as) the lit scene.

/// What the renderer writes for the meshes of one view (IRenderer::SetViewMode).
///
/// Per view: the Scene view can show normals while the Game view stays lit.
/// The values are what the mesh shader receives (FrameConstants::viewMode):
/// don't renumber them without changing mesh_shader.hlsl too.
enum class ViewMode : uint32_t {
    Lit          = 0, ///< The normal image: lights, ambient, tonemapped.
    Unlit        = 1, ///< Albedo only (texture * vertex colour * tint), exact colours, no tonemap.
    LightingOnly = 2, ///< The lighting on a white surface: albedo replaced by white, tonemapped.
    Normals      = 3, ///< World-space normals as colours, n * 0.5 + 0.5, exact, no tonemap.
};

/// The number of ViewMode values, for loops and menus.
inline constexpr uint32_t kViewModeCount = 4;

/// The name shown in menus ("Lighting Only").
/// @param mode The view mode.
/// @return Its label, or "Unknown" for a bad value.
constexpr const char* ViewModeLabel(const ViewMode mode) {
    switch (mode) {
        case ViewMode::Lit:          return "Lit";
        case ViewMode::Unlit:        return "Unlit";
        case ViewMode::LightingOnly: return "Lighting Only";
        case ViewMode::Normals:      return "Normals";
    }
    return "Unknown";
}

/// The name used on the command line and in settings files ("lighting-only").
/// @param mode The view mode.
/// @return Its name, or nullptr for a bad value.
constexpr const char* ViewModeName(const ViewMode mode) {
    switch (mode) {
        case ViewMode::Lit:          return "lit";
        case ViewMode::Unlit:        return "unlit";
        case ViewMode::LightingOnly: return "lighting-only";
        case ViewMode::Normals:      return "normals";
    }
    return nullptr;
}

/// Parses a ViewModeName, ignoring ASCII case ("Normals" works too).
/// @param name     The name to parse.
/// @param[out] out Receives the view mode.
/// @return False (and @p out unchanged) for null or an unknown name.
inline bool ViewModeFromName(const char* name, ViewMode* out) {
    if (!name || !out) return false;
    for (uint32_t i = 0; i < kViewModeCount; ++i) {
        const auto  mode     = static_cast<ViewMode>(i);
        const char* expected = ViewModeName(mode);
        const char* a        = name;
        const char* b        = expected;
        while (*a && *b) {
            const char lower = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a - 'A' + 'a') : *a;
            if (lower != *b) break;
            ++a;
            ++b;
        }
        if (*a == '\0' && *b == '\0') {
            *out = mode;
            return true;
        }
    }
    return false;
}

/// The ViewMode with this value, for a stored setting.
/// @param index The stored value.
/// @return The view mode, or ViewMode::Lit when it is out of range (a setting
///         from a newer or hand-edited file).
constexpr ViewMode ViewModeFromIndex(const uint32_t index) {
    return index < kViewModeCount ? static_cast<ViewMode>(index) : ViewMode::Lit;
}

/// Whether the view shows exact colours, so the tonemap pass only encodes to
/// sRGB (no exposure, no ACES).
/// @param mode The view mode.
/// @return True for Unlit and Normals.
constexpr bool ViewModeSkipsTonemap(const ViewMode mode) {
    return mode == ViewMode::Unlit || mode == ViewMode::Normals;
}