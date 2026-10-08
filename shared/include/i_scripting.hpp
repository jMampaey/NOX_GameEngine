#pragma once

#include "i_module.hpp"
#include "i_game_module.hpp"

// Callback fired on the main thread after a hot reload completes
// userData is whatever pointer you passed to SetReloadCallback
using ReloadCallback = void(*)(void* userData);

// Callback fired on the main thread when a hot reload fails for good: the new
// game.dll could not be loaded after all retries (the old game keeps running),
// or it loaded but did not start (no game runs until the next change).
// reason is a short human-readable description, valid only during the call.
using ReloadFailedCallback = void(*)(void* userData, const char* reason);

// Callback fired on the main thread during a hot reload, after the new
// game.dll was staged and right before the running game is shut down and
// unloaded — its components are still registered and in the scene. The
// editor snapshots the game's components here (Phase 17, Step 6). Not fired
// when staging fails (the old game keeps running) or when no game is loaded.
using BeforeUnloadCallback = void(*)(void* userData);

// ── IScripting ─────────────────────────────────────────────────────────────
// Implemented by engine.scripting.dll.
// Owns the file watcher thread and the game DLL lifetime.
// All methods except Init/Shutdown must be called from the main thread.
struct IScripting : IModule {
    virtual bool Init() = 0;

    // Load game.dll from path. Copies it to a temp file before loading so the
    // original stays writable by the compiler.
    // Returns false if the DLL or its factory functions can't be found.
    virtual bool LoadGame(const char* path, const GameContext& context) = 0;

    // Unload the current game.dll. Calls SaveState first if a module is live.
    // Safe to call even if no game is loaded
    virtual void UnloadGame() = 0;

    // Force an immediate reload - useful for a menu button.
    // Equivalent to what the file watcher triggers automatically
    virtual void ReloadGame() = 0;

    // Returns the live IGameModule, or nullptr if no game is loaded
    virtual IGameModule* GetGame() = 0;

    // Register a callback to be fired on the main thread after each reload.
    // Only one callback is supported. Pass nullptr to clear it
    virtual void SetReloadCallback(ReloadCallback callback, void* userData) = 0;

    // Register a callback for failed reloads (see ReloadFailedCallback).
    // Only one callback is supported. Pass nullptr to clear it
    virtual void SetReloadFailedCallback(ReloadFailedCallback callback, void* userData) = 0;

    // Register a callback for the moment before the old game is unloaded
    // during a reload (see BeforeUnloadCallback). Only one callback is
    // supported. Pass nullptr to clear it
    virtual void SetBeforeUnloadCallback(BeforeUnloadCallback callback, void* userData) = 0;

    // Call this once per frame from the main thread.
    // Checks the watcher flag and triggers a reload if game.dll has changed
    virtual void Tick() = 0;
};