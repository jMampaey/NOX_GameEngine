#pragma once

#include <cstdint>

/// @file
/// Debug view modes: what a view shows instead of (or as) the lit scene.

/// What the renderer writes for the meshes of one view (IRenderer::SetViewMode).
///
/// Per view: the Scene view can show normals while the Game view stays lit.
/// The values are what the mesh shader receives (FrameConstants::viewMode)
/// and what the editor state stores: don't renumber them without changing
/// mesh_shader.hlsl too. New modes go at the end.
enum class ViewMode : uint32_t {
    Lit              = 0, ///< The normal image: lights, ambient, tonemapped.
    BaseColor        = 1, ///< Albedo only (texture * vertex colour * tint), exact colours, no tonemap. Was "Unlit".
    LightingOnly     = 2, ///< The lighting on a white surface: albedo replaced by white, tonemapped.
    Normals          = 3, ///< World-space shading normals (normal map included) as colours, n * 0.5 + 0.5, exact.
    Roughness        = 4, ///< Perceptual roughness (factor * texture) as grey, exact.
    Metallic         = 5, ///< Metallic (factor * texture) as grey, exact.
    AmbientOcclusion = 6, ///< Ambient occlusion (texture, by strength) as grey, exact.
    /// Which shadow cascade covers each pixel (red, green, blue, yellow; grey
    /// past the shadow distance or without shadows), darkened where it is in
    /// shadow. Exact colours, no tonemap (Shadows step 5).
    ShadowCascades   = 7,
};

/// The number of ViewMode values, for loops and menus.
inline constexpr uint32_t kViewModeCount = 8;

/// The name shown in menus ("Lighting Only").
/// @param mode The view mode.
/// @return Its label, or "Unknown" for a bad value.
constexpr const char* ViewModeLabel(const ViewMode mode) {
    switch (mode) {
        case ViewMode::Lit:              return "Lit";
        case ViewMode::BaseColor:        return "Base Colour";
        case ViewMode::LightingOnly:     return "Lighting Only";
        case ViewMode::Normals:          return "Normals";
        case ViewMode::Roughness:        return "Roughness";
        case ViewMode::Metallic:         return "Metallic";
        case ViewMode::AmbientOcclusion: return "Ambient Occlusion";
        case ViewMode::ShadowCascades:   return "Shadow Cascades";
    }
    return "Unknown";
}

/// The name used on the command line and in settings files ("lighting-only").
/// @param mode The view mode.
/// @return Its name, or nullptr for a bad value.
constexpr const char* ViewModeName(const ViewMode mode) {
    switch (mode) {
        case ViewMode::Lit:              return "lit";
        case ViewMode::BaseColor:        return "base-color";
        case ViewMode::LightingOnly:     return "lighting-only";
        case ViewMode::Normals:          return "normals";
        case ViewMode::Roughness:        return "roughness";
        case ViewMode::Metallic:         return "metallic";
        case ViewMode::AmbientOcclusion: return "ao";
        case ViewMode::ShadowCascades:   return "shadow-cascades";
    }
    return nullptr;
}

/// @cond INTERNAL
namespace ViewModeDetail {
    // ASCII case-insensitive equality: `name` in any case, `expected` lower case
    inline bool EqualsLower(const char* name, const char* expected) {
        while (*name && *expected) {
            const char lower = (*name >= 'A' && *name <= 'Z') ? static_cast<char>(*name - 'A' + 'a') : *name;
            if (lower != *expected) return false;
            ++name;
            ++expected;
        }
        return *name == '\0' && *expected == '\0';
    }
}
/// @endcond

/// Parses a ViewModeName, ignoring ASCII case ("Normals" works too). The old
/// name "unlit" still reads as ViewMode::BaseColor.
/// @param name     The name to parse.
/// @param[out] out Receives the view mode.
/// @return False (and @p out unchanged) for null or an unknown name.
inline bool ViewModeFromName(const char* name, ViewMode* out) {
    if (!name || !out) return false;
    for (uint32_t i = 0; i < kViewModeCount; ++i) {
        const auto mode = static_cast<ViewMode>(i);
        if (ViewModeDetail::EqualsLower(name, ViewModeName(mode))) {
            *out = mode;
            return true;
        }
    }
    if (ViewModeDetail::EqualsLower(name, "unlit")) { // before PBR step 7
        *out = ViewMode::BaseColor;
        return true;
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
/// @return True for every mode except Lit and Lighting Only (and a bad value).
constexpr bool ViewModeSkipsTonemap(const ViewMode mode) {
    switch (mode) {
        case ViewMode::BaseColor:
        case ViewMode::Normals:
        case ViewMode::Roughness:
        case ViewMode::Metallic:
        case ViewMode::AmbientOcclusion:
        case ViewMode::ShadowCascades:   return true;
        case ViewMode::Lit:
        case ViewMode::LightingOnly:     return false;
    }
    return false;
}