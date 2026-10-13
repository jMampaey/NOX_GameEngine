#pragma once

#include "i_module.hpp"
#include "i_game_module.hpp"

/// @file
/// Scripting module interface: game.dll loading and hot reload (engine.scripting).

/// Fired on the main thread after a hot reload completes.
/// @param userData The pointer passed to IScripting::SetReloadCallback.
using ReloadCallback = void(*)(void* userData);

/// Fired on the main thread when a hot reload fails for good.
///
/// Either the new game.dll could not be loaded after all retries (the old game
/// keeps running), or it loaded but did not start (no game runs until the
/// next change).
/// @param userData The pointer passed to IScripting::SetReloadFailedCallback.
/// @param reason   Short human-readable description; valid only during the call.
using ReloadFailedCallback = void(*)(void* userData, const char* reason);

/// Fired on the main thread during a hot reload, right before the running game
/// is shut down and unloaded.
///
/// At this point the new game.dll has been staged and the old game's
/// components are still registered and in the scene. The editor snapshots the
/// game's components here. Not fired when staging fails (the old game keeps
/// running) or when no game is loaded.
/// @param userData The pointer passed to IScripting::SetBeforeUnloadCallback.
using BeforeUnloadCallback = void(*)(void* userData);

/// Owns the game.dll lifetime and hot reload.
///
/// Implemented by engine.scripting. Runs a file watcher thread that detects a
/// rebuilt game.dll; the reload itself always happens on the main thread
/// inside Tick().
///
/// All methods except Init() and Shutdown() must be called from the main thread.
struct IScripting : IModule {
    /// Starts the module, including the file watcher thread.
    /// @return False if the module could not start.
    virtual bool Init() = 0;

    /// Loads game.dll and starts the game.
    ///
    /// The DLL is copied to a temp file before loading, so the original stays
    /// writable by the compiler while the game runs.
    /// @param path    Path to game.dll.
    /// @param context Engine services handed to the game module.
    /// @return False if the DLL or its factory functions can't be found.
    virtual bool LoadGame(const char* path, const GameContext& context) = 0;

    /// Unloads the current game.dll, calling SaveState first if a module is live.
    ///
    /// Safe to call when no game is loaded.
    virtual void UnloadGame() = 0;

    /// Forces an immediate reload, e.g. from a menu button.
    ///
    /// Equivalent to what the file watcher triggers automatically.
    virtual void ReloadGame() = 0;

    /// Returns the live game module.
    /// @return The loaded IGameModule, or nullptr if no game is loaded.
    virtual IGameModule* GetGame() = 0;

    /// Registers the callback fired after each successful reload.
    ///
    /// Only one callback is supported; a new one replaces the previous one.
    /// @param callback Function to call, or nullptr to clear it.
    /// @param userData Passed back to the callback unchanged.
    virtual void SetReloadCallback(ReloadCallback callback, void* userData) = 0;

    /// Registers the callback fired when a reload fails (see ReloadFailedCallback).
    ///
    /// Only one callback is supported; a new one replaces the previous one.
    /// @param callback Function to call, or nullptr to clear it.
    /// @param userData Passed back to the callback unchanged.
    virtual void SetReloadFailedCallback(ReloadFailedCallback callback, void* userData) = 0;

    /// Registers the callback fired right before the old game is unloaded
    /// during a reload (see BeforeUnloadCallback).
    ///
    /// Only one callback is supported; a new one replaces the previous one.
    /// @param callback Function to call, or nullptr to clear it.
    /// @param userData Passed back to the callback unchanged.
    virtual void SetBeforeUnloadCallback(BeforeUnloadCallback callback, void* userData) = 0;

    /// Checks the watcher flag and performs a reload if game.dll changed.
    ///
    /// Call once per frame from the main thread. All reload callbacks fire
    /// from inside this call.
    virtual void Tick() = 0;
};