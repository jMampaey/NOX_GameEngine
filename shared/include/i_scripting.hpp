#pragma once

#include "i_module.hpp"
#include "i_game_module.hpp"

// Callback fired on the main thread after a hot reload completes
// userData is whatever pointer you passed to SetReloadCallback
using ReloadCallback = void(*)(void* userData);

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

    // Call this once per frame from the main thread.
    // Checks the watcher flag and triggers a reload if game.dll has changed
    virtual void Tick() = 0;
};
