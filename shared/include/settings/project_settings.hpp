#pragma once

#include "settings.hpp"
#include "types.hpp"
#include "input_bindings.hpp"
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
    vec3     gravity  = {0.f, -9.8f, 0.f}; ///< m/s²; applied when Play starts and while playing.
    uint32_t stepRate = 60;                ///< Fixed physics steps per second, independent of the frame rate.
};
/// @cond INTERNAL
NOX_SETTINGS(ProjectPhysicsSettings, "settings.Project.Physics", Project, "Project/Physics", gravity, stepRate)
NOX_META(ProjectPhysicsSettings) {
    r.Meta(&ProjectPhysicsSettings::gravity).Range(-1000.f, 1000.f).Tooltip("Applied when Play starts and while playing");
    r.Meta(&ProjectPhysicsSettings::stepRate).Range(10.f, 1000.f)
        .Tooltip("Physics updates per second, independent of the frame rate");
}
/// @endcond

/// Window settings of the standalone game ("settings.Project.Window").
struct ProjectWindowSettings {
    char     title[64]  = "Nox Game"; ///< Window title.
    uint32_t width      = 1280;       ///< Client width in pixels (320-7680).
    uint32_t height     = 720;        ///< Client height in pixels (240-4320).
    bool     fullscreen = false;      ///< Borderless full screen.
};
/// @cond INTERNAL
NOX_SETTINGS(ProjectWindowSettings, "settings.Project.Window", Project, "Project/Game Window", title, width, height,
             fullscreen)
NOX_META(ProjectWindowSettings) {
    r.Meta(&ProjectWindowSettings::title).Tooltip("Window title of the standalone game");
    r.Meta(&ProjectWindowSettings::width).Range(320.f, 7680.f);
    r.Meta(&ProjectWindowSettings::height).Range(240.f, 4320.f);
    r.Meta(&ProjectWindowSettings::fullscreen).Tooltip("Borderless full screen in the standalone game");
}
/// @endcond

/// Rendering settings ("settings.Project.Rendering").
///
/// A project setting, not a user one, so the packaged game renders the same
/// on every machine. Both hosts apply it at startup
/// (ProjectSettings::ApplyRendering); the editor again whenever it changes.
struct ProjectRenderingSettings {
    /// Draw every view's depth first, then shade each visible pixel once
    /// (IRenderer::SetDepthPrepass). The image is the same either way.
    bool depthPrepass = true;
};
/// @cond INTERNAL
NOX_SETTINGS(ProjectRenderingSettings, "settings.Project.Rendering", Project, "Project/Rendering", depthPrepass)
NOX_META(ProjectRenderingSettings) {
    r.Meta(&ProjectRenderingSettings::depthPrepass)
        .Tooltip("Draw depth first, then shade each visible pixel once. Same image, usually faster with overdraw");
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
    r.Meta(&ProjectInputSettings::bindings)
        .Tooltip("Actions and their bindings, e.g. Jump: Button = Key(Space), Pad(A); applied when Play starts");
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

    /// Applies settings.Project.Rendering to the renderer (the depth prepass).
    /// @param rendering The rendering settings.
    /// @param renderer  Renderer to configure; nothing happens for null.
    inline void ApplyRendering(const ProjectRenderingSettings& rendering, IRenderer* renderer) {
        if (renderer) renderer->SetDepthPrepass(rendering.depthPrepass);
    }

} // namespace ProjectSettings