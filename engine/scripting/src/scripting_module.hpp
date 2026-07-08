#pragma once

#include "i_scripting.hpp"

#define WIN32_LEAN_AND_MEAN
#include "Windows.h"
#include <atomic>
#include <cstdint>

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

    // ── File watcher ───────────────────────────────────────────────────────
    HANDLE                  m_watcherThread  = nullptr;
    std::atomic<bool>       m_reloadPending  = false;
    std::atomic<bool>       m_watcherStop    = false;
    std::atomic<uint64_t>   m_lastWriteTime  = 0;   // packed FILETIME, atomically accessed

    // ── Helpers ────────────────────────────────────────────────────────────

    // Load the DLL at path (already copied to temp). Resolves factory fns.
    bool LoadDLL(const char* path);

    // Unload without touching state — raw DLL teardown only
    void UnloadDLL();

    // Build a unique temp path for the copy:  game_<timestamp>.dll
    void MakeTempPath(char* outBuf, uint32_t bufSize) const;

    // Query the last-write FILETIME of the source DLL
    static FILETIME GetLastWriteTime(const char* path);

    // Watcher thread entry point
    static DWORD WINAPI WatcherThreadProc(void* param);
};
