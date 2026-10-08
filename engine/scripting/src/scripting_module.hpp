#pragma once

#include "i_scripting.hpp"

#define WIN32_LEAN_AND_MEAN
#include "Windows.h"
#include <atomic>
#include <cstdint>

// ── ScriptingModule ────────────────────────────────────────────────────────
// Loads game.dll from a temp copy (so the compiler can keep writing the
// original) and hot-reloads it when the original changes.
//
// Reload order — the old game only stops once the new one is ready:
//   1. Copy the new game.dll to a temp path and LoadLibrary it (StageDLL).
//      While the linker is still writing the file this fails (error 2: file
//      being replaced, error 32: still locked). The CURRENT game then keeps
//      running untouched, and the reload is retried every kRetryDelayMs, up
//      to kMaxRetries times.
//   2. Only then: SaveState → Shutdown → unload the old game. Unloading
//      removes the old game's components from the ComponentRegistry (they
//      point into the DLL being freed), see UnloadDLL.
//   3. Create + Init the new game (ActivateDLL), LoadState.
// So an early or failed reload never loses the running game or its state.
class ScriptingModule : public IScripting {
public:
    // Module
    bool Init() override;
    void Shutdown() override;

    // IScripting
    bool LoadGame(const char* path, const GameContext& context) override;
    void UnloadGame() override;
    void ReloadGame() override;
    IGameModule* GetGame() override;
    void SetReloadCallback(ReloadCallback callback, void* userData) override;
    void SetReloadFailedCallback(ReloadFailedCallback callback, void* userData) override;
    void SetBeforeUnloadCallback(BeforeUnloadCallback callback, void* userData) override;
    void Tick() override;

private:
    using FnCreate = IGameModule*(*)();
    using FnDestroy = void(*)(IGameModule*);

    // ── Game DLL state ─────────────────────────────────────────────────────
    HMODULE      m_gameLib     = nullptr;
    IGameModule* m_gameModule  = nullptr;
    FnCreate     m_fnCreate    = nullptr;
    FnDestroy    m_fnDestroy   = nullptr;

    // Path to the original game.dll the compiler writes to
    char m_sourcePath[MAX_PATH] = {};
    // Path to the temp copy we actually loaded
    char m_loadedPath[MAX_PATH] = {};

    // Context forwarded to IGameModule::Init on every load and reload
    GameContext m_context;

    // ── Reload callback ────────────────────────────────────────────────────
    ReloadCallback m_reloadCallback = nullptr;
    void*          m_reloadUserData = nullptr;

    ReloadFailedCallback m_reloadFailedCallback = nullptr;
    void*                m_reloadFailedUserData = nullptr;

    BeforeUnloadCallback m_beforeUnloadCallback = nullptr;
    void*                m_beforeUnloadUserData = nullptr;

    // ── Reload retries ─────────────────────────────────────────────────────
    static constexpr uint64_t kRetryDelayMs = 250;
    static constexpr uint32_t kMaxRetries   = 20; // ≈ 5 seconds of linker time
    uint64_t m_retryAtMs  = 0; // GetTickCount64 time of the next retry; 0 = none scheduled
    uint32_t m_retryCount = 0;

    // ── File watcher ───────────────────────────────────────────────────────
    HANDLE                  m_watcherThread  = nullptr;
    std::atomic<bool>       m_reloadPending  = false;
    std::atomic<bool>       m_watcherStop    = false;
    std::atomic<uint64_t>   m_lastWriteTime  = 0;   // packed FILETIME, atomically accessed

    // ── Helpers ────────────────────────────────────────────────────────────

    // A new game.dll copied to a temp path and loaded, factory functions
    // resolved — but no game module created yet
    struct StagedDLL {
        HMODULE   lib     = nullptr;
        FnCreate  create  = nullptr;
        FnDestroy destroy = nullptr;
        char      path[MAX_PATH] = {};
    };

    // Copy m_sourcePath to a new temp path, LoadLibrary it and resolve
    // CreateGame / DestroyGame. On failure everything is cleaned up (library
    // freed, temp copy deleted), *outError holds the Win32 error of the step
    // that failed, and the running game is not touched.
    bool StageDLL(StagedDLL* out, DWORD* outError) const;

    // Make a staged DLL the live game: create the module and Init it with the
    // stored context. On failure the staged DLL is unloaded and deleted.
    bool ActivateDLL(const StagedDLL& staged);

    // Unload without touching game state: unregister the game's components,
    // destroy the module, free the library. Every path that frees game.dll
    // goes through here.
    void UnloadDLL();

    // Build a unique temp path for the copy:  game_<timestamp>.dll
    void MakeTempPath(char* outBuf, uint32_t bufSize) const;

    // Query the last-write FILETIME of the source DLL
    static FILETIME GetLastWriteTime(const char* path);

    // Watcher thread entry point
    static DWORD WINAPI WatcherThreadProc(void* param);
};