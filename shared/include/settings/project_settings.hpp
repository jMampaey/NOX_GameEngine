#pragma once

#include "settings.hpp"
#include "types.hpp"
#include "input_bindings.hpp"
#include "i_physics.hpp"
#include "i_renderer.hpp"

#include <string>
#include <vector>

/// @file
/// Project settings: the game's own settings, saved in game/project.noxproject.
///
/// Committed and shared, unlike user settings. The editor edits them in
/// Edit > Project Settings… and saves them on purpose (Save, Ctrl+S), like a
/// scene or a material, never automatically. game.exe reads the same file
/// through the same SettingsFile code.
///
/// NOX_SETTINGS registers per module, so every executable that includes this
/// header (editor, game.exe, the tests) registers these types with its own
/// SettingsRegistry::RegisterAll. game.dll doesn't include it.

/// Size of the path fields in project settings, including the NUL.
constexpr uint32_t kProjectPathSize = 260;

/// General project settings ("settings.Project.General").
struct ProjectGeneralSettings {
    /// Scene opened first, relative to the content root with '/' separators.
    ///
    /// The content root is game/assets in the editor and the packaged game's
    /// folder in game.exe. The editor opens it at startup when it has no last
    /// scene of its own; game.exe always opens it.
    char startupScene[kProjectPathSize] = "scenes/default.noxscene";
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectGeneralSettings, "settings.Project.General", Project, "Project/General", startupScene)
NOX_META(ProjectGeneralSettings) {
    r.Meta(&ProjectGeneralSettings::startupScene).Tooltip("Scene file to open first, relative to game/assets");
}

/// @endcond

/// Physics settings ("settings.Project.Physics").
struct ProjectPhysicsSettings {
    vec3 gravity = {0.f, -9.8f, 0.f}; ///< m/s²; applied when Play starts and while playing.
    uint32_t stepRate = 60; ///< Fixed physics steps per second, independent of the frame rate.
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectPhysicsSettings, "settings.Project.Physics", Project, "Project/Physics", gravity, stepRate)
NOX_META(ProjectPhysicsSettings) {
    r.Meta(&ProjectPhysicsSettings::gravity).Range(-1000.f, 1000.f).Tooltip(
        "Applied when Play starts and while playing");
    r.Meta(&ProjectPhysicsSettings::stepRate).Range(10.f, 1000.f).Tooltip(
        "Physics updates per second, independent of the frame rate");
}

/// @endcond

/// Which collision layers collide with which ("settings.Project.Collision").
///
/// One bool per pair of layers, so the matrix is symmetric by construction
/// and the project file reads as plain words. The defaults are
/// CollisionMatrix::Default(). The editor shows it as a grid under
/// Project/Physics (CollisionMatrixEditor) and applies it when Play starts
/// and while playing; game.exe at startup. Turned into a CollisionMatrix by
/// ProjectSettings::CollisionMatrixFrom; ProjectSettings::CollisionPair
/// finds the bool for two layers.
struct ProjectCollisionSettings {
    /// @name Pairs (true: they collide)
    /// @{
    bool worldWorld = false; ///< Static geometry never needs contacts with itself.
    bool worldDynamic = true; ///< World and Dynamic.
    bool worldCharacter = true; ///< World and Character.
    bool worldEnemy = true; ///< World and Enemy.
    bool worldTrigger = false; ///< World and Trigger.
    bool dynamicDynamic = true; ///< Dynamic and Dynamic.
    bool dynamicCharacter = true; ///< Dynamic and Character.
    bool dynamicEnemy = true; ///< Dynamic and Enemy.
    bool dynamicTrigger = true; ///< Dynamic and Trigger.
    bool characterCharacter = true; ///< Character and Character.
    bool characterEnemy = true; ///< Character and Enemy.
    bool characterTrigger = true; ///< Character and Trigger.
    bool enemyEnemy = true; ///< Enemy and Enemy.
    bool enemyTrigger = true; ///< Enemy and Trigger.
    bool triggerTrigger = false; ///< Trigger and Trigger.
    /// @}
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectCollisionSettings, "settings.Project.Collision", Project, "Project/Physics", worldWorld,
             worldDynamic, worldCharacter, worldEnemy, worldTrigger, dynamicDynamic, dynamicCharacter, dynamicEnemy,
             dynamicTrigger, characterCharacter, characterEnemy, characterTrigger, enemyEnemy, enemyTrigger,
             triggerTrigger)
NOX_META(ProjectCollisionSettings) {
    r.Meta(&ProjectCollisionSettings::worldWorld).Tooltip("Static geometry against itself: never needed");
}

/// @endcond

/// Window settings of the standalone game ("settings.Project.Window").
struct ProjectWindowSettings {
    char title[64] = "Nox Game"; ///< Window title.
    uint32_t width = 1280; ///< Client width in pixels (320-7680).
    uint32_t height = 720; ///< Client height in pixels (240-4320).
    bool fullscreen = false; ///< Borderless full screen.
    /// nox_game.exe: hide the cursor and keep it inside the window while the
    /// window has focus. Released on Alt+Tab, restored when focus comes back.
    bool lockCursor = true;
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectWindowSettings, "settings.Project.Window", Project, "Project/Game Window", title, width, height,
             fullscreen, lockCursor)
NOX_META(ProjectWindowSettings) {
    r.Meta(&ProjectWindowSettings::title).Tooltip("Window title of the standalone game");
    r.Meta(&ProjectWindowSettings::width).Range(320.f, 7680.f);
    r.Meta(&ProjectWindowSettings::height).Range(240.f, 4320.f);
    r.Meta(&ProjectWindowSettings::fullscreen).Tooltip("Borderless full screen in the standalone game");
    r.Meta(&ProjectWindowSettings::lockCursor).Tooltip(
        "Packaged game: hide the cursor and keep it in the window while it has focus");
}

/// @endcond

/// @cond INTERNAL
NOX_REFLECT_ENUM(ShadowFilter, "Hard", "PCF3x3", "PCF5x5")
/// @endcond

/// Rendering settings ("settings.Project.Rendering").
///
/// A project setting, not a user one, so the packaged game renders the same
/// on every machine. Both hosts apply it at startup
/// (ProjectSettings::ApplyRendering); the editor again whenever it changes
/// (RenderingSettingsSync).
///
/// The shadow fields are the directional light's cascaded shadow maps
/// (ShadowSettings). Whether a light casts shadows, and its biases, are on
/// the light itself (nox.DirectionalLight). Project files saved before the
/// shadow fields existed load with shadows on at the defaults.
struct ProjectRenderingSettings {
    /// Draw every view's depth first, then shade each visible pixel once
    /// (IRenderer::SetDepthPrepass). The image is the same either way.
    bool depthPrepass = true;

    /// @name Shadows (see ShadowSettings)
    /// @{
    bool shadows = true; ///< Directional light shadows on or off.
    uint32_t shadowCascades = 3; ///< 1-4.
    uint32_t shadowResolution = 2048; ///< 512, 1024, 2048 or 4096 (other values round down).
    float shadowDistance = 60.f; ///< Metres from the camera.
    float shadowSplitLambda = 0.7f; ///< 0 = even splits, 1 = logarithmic.
    ShadowFilter shadowFilter = ShadowFilter::PCF3x3; ///< Edge softness.
    /// @}
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectRenderingSettings, "settings.Project.Rendering", Project, "Project/Rendering", depthPrepass,
             shadows, shadowCascades, shadowResolution, shadowDistance, shadowSplitLambda, shadowFilter)
NOX_META(ProjectRenderingSettings) {
    r.Meta(&ProjectRenderingSettings::depthPrepass).Tooltip(
        "Draw depth first, then shade each visible pixel once. Same image, usually faster with overdraw");
    r.Meta(&ProjectRenderingSettings::shadows).Tooltip(
        "Shadows from the directional light (the light needs Cast Shadows on too)");
    r.Meta(&ProjectRenderingSettings::shadowCascades).Range(1.f, 4.f).Tooltip(
        "Shadow maps along the view: more keeps distant shadows sharp, each costs a shadow pass").VisibleIf(
        [](const ProjectRenderingSettings& s) { return s.shadows; });
    r.Meta(&ProjectRenderingSettings::shadowResolution).Range(512.f, 4096.f).Tooltip(
        "Texels per side of each shadow map: 512, 1024, 2048 or 4096 (other values round down)").VisibleIf(
        [](const ProjectRenderingSettings& s) { return s.shadows; });
    r.Meta(&ProjectRenderingSettings::shadowDistance).Range(1.f, 1000.f).Tooltip(
        "Metres from the camera where shadows end. Shorter is sharper").VisibleIf(
        [](const ProjectRenderingSettings& s) { return s.shadows; });
    r.Meta(&ProjectRenderingSettings::shadowSplitLambda).Range(0.f, 1.f).Tooltip(
        "How the cascades split the distance: 0 evenly, 1 with much more detail near the camera").VisibleIf(
        [](const ProjectRenderingSettings& s) { return s.shadows; });
    r.Meta(&ProjectRenderingSettings::shadowFilter).Tooltip(
        "Shadow edge softness: Hard (one lookup), PCF3x3 (soft), PCF5x5 (softer, more cost)").VisibleIf(
        [](const ProjectRenderingSettings& s) { return s.shadows; });
}

/// @endcond

/// Size of ProjectInputSettings::bindings, including the NUL.
constexpr uint32_t kProjectInputBindingsSize = 4096;

/// Input actions and bindings ("settings.Project.Input").
struct ProjectInputSettings {
    /// Actions and bindings as text, in the format described in input_bindings.hpp.
    ///
    /// The editor applies them when Play starts; game.exe at startup.
    char bindings[kProjectInputBindingsSize] = NOX_DEFAULT_INPUT_BINDINGS;
};

/// @cond INTERNAL
NOX_SETTINGS(ProjectInputSettings, "settings.Project.Input", Project, "Project/Input", bindings)
NOX_META(ProjectInputSettings) {
    r.Meta(&ProjectInputSettings::bindings).Tooltip(
        "Actions and their bindings, e.g. Jump: Button = Key(Space), Pad(A); applied when Play starts");
}

/// @endcond

/// Helpers that turn project settings into something the engine uses.
namespace ProjectSettings {
    /// Returns the startup scene as a full path.
    /// @param settings    Registry holding the project settings.
    /// @param contentRoot game/assets in the editor, the packaged game's folder in game.exe.
    /// @return The path under @p contentRoot, or empty if the setting is empty.
    std::string StartupScenePath(const SettingsRegistry& settings, const std::string& contentRoot);

    /// Parses settings.Project.Input and applies it to the input module.
    ///
    /// Every earlier binding is replaced.
    /// @param settings Registry holding the project settings.
    /// @param input    Input module to configure.
    /// @param[out] warnings Optional; receives anything that was skipped.
    /// @return Number of actions defined.
    uint32_t ApplyInputBindings(const SettingsRegistry& settings, IInput* input,
                                std::vector<std::string>* warnings = nullptr);

    /// Returns the bool for a pair of layers, in either order.
    /// @param collision The collision settings.
    /// @param a A real layer.
    /// @param b A real layer.
    /// @return The pair's field, or null for Auto or an unknown layer.
    bool* CollisionPair(ProjectCollisionSettings& collision, CollisionLayer a, CollisionLayer b);

    /// @copydoc CollisionPair(ProjectCollisionSettings&, CollisionLayer, CollisionLayer)
    const bool* CollisionPair(const ProjectCollisionSettings& collision, CollisionLayer a, CollisionLayer b);

    /// The collision settings as the physics module takes them.
    /// @param collision The collision settings.
    /// @return The matrix; symmetric by construction.
    CollisionMatrix CollisionMatrixFrom(const ProjectCollisionSettings& collision);

    /// The shadow part of the rendering settings, as the renderer takes it.
    /// @param rendering The rendering settings.
    /// @return The ShadowSettings (not yet clamped: the renderer does that).
    inline ShadowSettings ShadowSettingsFrom(const ProjectRenderingSettings& rendering) {
        ShadowSettings shadows;
        shadows.enabled = rendering.shadows;
        shadows.cascadeCount = rendering.shadowCascades;
        shadows.resolution = rendering.shadowResolution;
        shadows.maxDistance = rendering.shadowDistance;
        shadows.splitLambda = rendering.shadowSplitLambda;
        shadows.filter = rendering.shadowFilter;
        return shadows;
    }

    /// Applies settings.Project.Rendering to the renderer: the depth prepass
    /// and the shadow quality.
    /// @param rendering The rendering settings.
    /// @param renderer  Renderer to configure; nothing happens for null.
    inline void ApplyRendering(const ProjectRenderingSettings& rendering, IRenderer* renderer) {
        if (!renderer) return;
        renderer->SetDepthPrepass(rendering.depthPrepass);
        renderer->SetShadowSettings(ShadowSettingsFrom(rendering));
    }
} // namespace ProjectSettings
