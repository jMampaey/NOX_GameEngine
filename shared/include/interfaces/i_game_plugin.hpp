#pragma once

#include <cstdint>

/// @file
/// Game plugins: the one header a plugin DLL for nox_game.exe needs. Includes no other Nox header.
///
/// A plugin is a DLL in the `game_plugins` folder next to nox_game.exe. The
/// game only looks there when it is started with `--plugins`. Packaging never
/// copies the folder. The editor has plugins of its own: i_editor_plugin.hpp.
///
/// @code
/// class MyPlugin : public IGamePlugin {
/// public:
///     const char* Name() const override { return "My plugin"; }
///     bool Start(const GamePluginContext& context) override {
///         m_context = context;
///         return true;
///     }
///     void Update() override {}  // once per frame
///     void Stop() override {}
/// private:
///     GamePluginContext m_context;
/// };
/// NOX_GAME_PLUGIN(MyPlugin)
/// @endcode
///
/// The DLL boundary rules apply: no STL types and no exceptions across it.
/// Put only the plugin itself in the folder and link its libraries statically:
/// every DLL in there is treated as a plugin.

/// Version of everything in this header. Raised on every change to it, so a
/// plugin built against another version is refused instead of crashing.
inline constexpr uint32_t NOX_GAME_PLUGIN_API_VERSION = 2;

/// Severity of a message a plugin logs.
enum class GamePluginLogLevel : uint32_t {
    Info,    ///< Normal information.
    Warning, ///< Something needs attention.
    Error    ///< Something failed.
};

/// What one frame measured, the same numbers the stats overlay is made from.
struct GameFrameStats {
    uint64_t frame     = 0;   ///< Goes up by one per measured frame; 0 before the first. Unchanged: no new frame.
    float    frameMs   = 0.f; ///< The frame's wall-clock time, start to start.
    float    gpuMs     = 0.f; ///< GPU time of the renderer's last finished frame; 0 if unknown.
    float    physicsMs = 0.f; ///< CPU time in physics steps; 0 in a frame without a step.
    uint32_t drawCalls = 0;   ///< Draw calls of the renderer's last finished frame, over every view and pass.
};

/// The stats overlay (FPS, frame times, draw calls), the same one F3 switches
/// and `--stats` starts with. Main thread only.
class IStatsOverlayControls {
public:
    virtual ~IStatsOverlayControls() = default;

    /// Shows or hides the overlay.
    /// @param visible True to show it.
    virtual void SetVisible(bool visible) = 0;
    /// Returns whether the overlay is on. Also changes when the player presses F3.
    /// @return True while it is on.
    [[nodiscard]] virtual bool IsVisible() const = 0;

    /// Returns the newest frame's numbers, also while the overlay is off.
    /// They stay the same while the window is minimized, because nothing is drawn.
    /// @return The numbers; frame is 0 before the first frame.
    [[nodiscard]] virtual GameFrameStats LastFrame() const = 0;
};

/// What the game gives a plugin. Everything stays valid until Stop() returns.
struct GamePluginContext {
    /// The stats overlay. Never null in Start().
    IStatsOverlayControls* stats = nullptr;

    /// Writes a line to the game's log, with the plugin's file name in front of
    /// it. The only member that may be called from any thread. Never null in
    /// Start(). Pass logUser as the first argument.
    void (*log)(void* logUser, GamePluginLogLevel level, const char* message) = nullptr;

    /// Goes with log.
    void* logUser = nullptr;
};

/// A game plugin. The game makes every call on the main thread.
class IGamePlugin {
public:
    virtual ~IGamePlugin() = default;

    /// Returns the plugin's name for the log.
    /// @return A string that lives as long as the plugin.
    [[nodiscard]] virtual const char* Name() const = 0;

    /// Starts the plugin, once, after the scene is loaded and before the first frame.
    /// @param context What the plugin may use; copy it to keep it.
    /// @return False if the plugin can't work. It is then unloaded without a Stop() call.
    virtual bool Start(const GamePluginContext& context) = 0;

    /// Runs once per frame, also while the window is minimized. Must not block:
    /// the game waits for it.
    virtual void Update() = 0;

    /// Stops the plugin when the game closes, before anything else shuts down.
    /// Every thread the plugin started must have ended when this returns,
    /// because the DLL is unloaded next.
    virtual void Stop() = 0;
};

/// Exports the three functions the game looks for. Use once per DLL, in a .cpp file.
/// @param PluginClass The class derived from IGamePlugin; needs a default constructor.
#define NOX_GAME_PLUGIN(PluginClass)                                                                               \
    extern "C" __declspec(dllexport) uint32_t     GetGamePluginApiVersion() { return NOX_GAME_PLUGIN_API_VERSION; } \
    extern "C" __declspec(dllexport) IGamePlugin* CreateGamePlugin() { return new PluginClass(); }                 \
    extern "C" __declspec(dllexport) void         DestroyGamePlugin(IGamePlugin* plugin) { delete plugin; }