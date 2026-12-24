#pragma once

#include <cstdint>

/// @file
/// Editor plugins: the one header a plugin DLL needs. Includes no other Nox header.
///
/// A plugin is a DLL in the `plugins` folder next to editor.exe. The editor
/// loads every DLL in that folder at startup; without the folder nothing
/// happens. nox_game.exe never loads plugins, and packaging never copies them.
///
/// @code
/// class MyPlugin : public IEditorPlugin {
/// public:
///     const char* Name() const override { return "My plugin"; }
///     bool Start(const EditorPluginContext& context) override {
///         m_context = context;
///         return true;
///     }
///     void Update() override {}  // once per frame
///     void Stop() override {}
/// private:
///     EditorPluginContext m_context;
/// };
/// NOX_EDITOR_PLUGIN(MyPlugin)
/// @endcode
///
/// The DLL boundary rules apply: no STL types and no exceptions across it.
/// Put only the plugin itself in the folder and link its libraries statically:
/// every DLL in there is treated as a plugin.

/// Version of everything in this header. Raised on every change to it, so a
/// plugin built against another version is refused instead of crashing.
inline constexpr uint32_t NOX_EDITOR_PLUGIN_API_VERSION = 1;

/// What the editor is doing.
enum class EditorPlayState : uint32_t {
    Editing, ///< Not playing.
    Playing, ///< The game runs.
    Paused   ///< Playing, but frozen.
};

/// Severity of a message a plugin logs.
enum class EditorPluginLogLevel : uint32_t {
    Info,    ///< Normal information.
    Warning, ///< Something needs attention.
    Error    ///< Something failed.
};

/// The editor's play controls, the same ones its toolbar uses. Main thread only.
///
/// A command that doesn't fit the current state does nothing. Read State()
/// afterwards to see what happened.
class IPlayControls {
public:
    virtual ~IPlayControls() = default;

    /// Starts playing, or resumes when paused. Ignored while the editor has a
    /// popup or dialog open or a mouse button is held.
    virtual void Play() = 0;
    /// Pauses while playing.
    virtual void Pause() = 0;
    /// Runs one frame while paused. At most one step runs per editor frame.
    virtual void Step() = 0;
    /// Stops playing and restores the scene.
    virtual void Stop() = 0;
    /// Returns what the editor is doing now.
    /// @return The current state.
    [[nodiscard]] virtual EditorPlayState State() const = 0;
};

/// What the editor gives a plugin. Everything stays valid until Stop() returns.
struct EditorPluginContext {
    /// The play controls. Never null in Start().
    IPlayControls* play = nullptr;

    /// Writes a line to the editor's Console, with the plugin's file name in
    /// front of it. The only member that may be called from any thread.
    /// Never null in Start(). Pass logUser as the first argument.
    void (*log)(void* logUser, EditorPluginLogLevel level, const char* message) = nullptr;

    /// Goes with log.
    void* logUser = nullptr;
};

/// An editor plugin. The editor makes every call on the main thread.
class IEditorPlugin {
public:
    virtual ~IEditorPlugin() = default;

    /// Returns the plugin's name for the log.
    /// @return A string that lives as long as the plugin.
    [[nodiscard]] virtual const char* Name() const = 0;

    /// Starts the plugin, once, at the end of the editor's startup.
    /// @param context What the plugin may use; copy it to keep it.
    /// @return False if the plugin can't work. It is then unloaded without a Stop() call.
    virtual bool Start(const EditorPluginContext& context) = 0;

    /// Runs once per frame, before the editor looks at input and play mode.
    /// Must not block: the editor waits for it.
    virtual void Update() = 0;

    /// Stops the plugin when the editor closes, before anything else shuts down.
    /// Every thread the plugin started must have ended when this returns,
    /// because the DLL is unloaded next.
    virtual void Stop() = 0;
};

/// Exports the three functions the editor looks for. Use once per DLL, in a .cpp file.
/// @param PluginClass The class derived from IEditorPlugin; needs a default constructor.
#define NOX_EDITOR_PLUGIN(PluginClass)                                                                                 \
    extern "C" __declspec(dllexport) uint32_t       GetEditorPluginApiVersion() { return NOX_EDITOR_PLUGIN_API_VERSION; } \
    extern "C" __declspec(dllexport) IEditorPlugin* CreateEditorPlugin() { return new PluginClass(); }                 \
    extern "C" __declspec(dllexport) void           DestroyEditorPlugin(IEditorPlugin* plugin) { delete plugin; }