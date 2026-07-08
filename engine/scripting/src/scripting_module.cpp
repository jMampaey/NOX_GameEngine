#include "scripting_module.hpp"

#include <cstdio>

// ── FILETIME <-> uint64_t packing helpers ──────────────────────────────────
static uint64_t PackFileTime(FILETIME ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

static FILETIME UnpackFileTime(uint64_t v) {
    FILETIME ft;
    ft.dwHighDateTime = static_cast<DWORD>(v >> 32);
    ft.dwLowDateTime = static_cast<DWORD>(v & 0xFFFFFFFF);
    return ft;
}

// ── IModule ────────────────────────────────────────────────────────────────

bool ScriptingModule::Init() { return true; }

void ScriptingModule::Shutdown() {
    // Stop the watcher thread before touching any other state
    m_watcherStop.store(true);
    if (m_watcherThread) {
        WaitForSingleObject(m_watcherThread, 2000);
        CloseHandle(m_watcherThread);
        m_watcherThread = nullptr;
    }

    UnloadGame();
}

// ── IScripting ─────────────────────────────────────────────────────────────

bool ScriptingModule::LoadGame(const char* path) {
    if (!path || path[0] == '\0') {
        printf("Scripting: LoadGame called with empty path\n");
        return false;
    }

    // Stash the source path so the watcher knows what to poll
    strncpy_s(m_sourcePath, sizeof(m_sourcePath), path, _TRUNCATE);

    // Record the current write time as the baseline so the watcher doesn't immediately trigger a reload
    // on first load
    m_lastWriteTime.store(PackFileTime(GetLastWriteTime(m_sourcePath)));

    // Copy to a temp file and load the copy
    char tempPath[MAX_PATH] = {};
    MakeTempPath(tempPath, sizeof(tempPath));

    if (!CopyFileA(m_sourcePath, tempPath, FALSE)) {
        printf("Scripting: failed to copy %s -> %s (error %lu)\n", m_sourcePath, tempPath, GetLastError());
        return false;
    }

    if (!LoadDLL(tempPath)) { return false; }

    if (!m_gameModule->Init()) {
        printf("Scripting: IGameModule::Init() failed\n");
        UnloadDLL();
        return false;
    }

    printf("Scripting: loaded %s\n", tempPath);
    // Start the file watcher thread if it isn't running yet
    if (!m_watcherThread) {
        m_watcherStop.store(false);
        m_watcherThread = CreateThread(nullptr, 0, WatcherThreadProc, this, 0, nullptr);
    }

    return true;
}

void ScriptingModule::UnloadGame() {
    if (!m_gameModule) return;

    m_gameModule->Shutdown();
    UnloadDLL();

    // Delete the temp copy - it's no longer needed and we don't want stale copies
    // accumulating on disk
    if (m_loadedPath[0] != '\0') {
        DeleteFileA(m_loadedPath);
        m_loadedPath[0] = '\0';
    }
}

void ScriptingModule::ReloadGame() {
    if (m_sourcePath[0] == '\0') {
        printf("Scripting: ReloadGame called but no source path set\n");
        return;
    }

    printf("Scripting: reloading %s\n", m_sourcePath);

    // ── Save state from the live module ───────────────────────────────────
    StateBlob blob = {};
    if (m_gameModule) {
        m_gameModule->SaveState(blob);
        m_gameModule->Shutdown();
        UnloadDLL();

        // Clean up the old temp copy
        if (m_loadedPath[0] != '\0') {
            DeleteFileA(m_loadedPath);
            m_loadedPath[0] = '\0';
        }
    }

    // ── Copy and load the new DLL ─────────────────────────────────────────
    char tempPath[MAX_PATH] = {};
    MakeTempPath(tempPath, sizeof(tempPath));

    if (!CopyFileA(m_sourcePath, tempPath, FALSE)) {
        printf("Scripting: reload failed — could not copy DLL (error %lu)\n", GetLastError());
        return;
    }

    if (!LoadDLL(tempPath)) {
        printf("Scripting: reload failed — LoadDLL returned false\n");
        return;
    }

    if (!m_gameModule->Init()) {
        printf("Scripting: reload failed — IGameModule::Init() returned false\n");
        UnloadDLL();
        return;
    }

    // ── Restore state into the new module ─────────────────────────────────
    if (blob.size > 0) m_gameModule->LoadState(blob);

    // Update the write-time baseline so the watcher doesn't re-fire
    m_lastWriteTime.store(PackFileTime(GetLastWriteTime(m_sourcePath)));

    printf("Scripting: reload complete (%u bytes of state preserved)\n", blob.size);

    if (m_reloadCallback) m_reloadCallback(m_reloadUserData);
}

IGameModule* ScriptingModule::GetGame() { return m_gameModule; }

void ScriptingModule::SetReloadCallback(ReloadCallback callback, void* userData) {
    m_reloadCallback = callback;
    m_reloadUserData = userData;
}

void ScriptingModule::Tick() {
    // The watcher thread sets this flag; we do the actual reload here on
    // the main thread so D3D12 and ImGui are never touched from a worker
    if (m_reloadPending.exchange(false)) ReloadGame();
}

// ── Helpers ────────────────────────────────────────────────────────────────

bool ScriptingModule::LoadDLL(const char* path) {
    m_gameLib = LoadLibraryA(path);
    if (!m_gameLib) {
        printf("Scripting: LoadLibrary failed for %s (error %lu)\n", path, GetLastError());
        return false;
    }

    m_fnCreate = reinterpret_cast<FnCreate>(GetProcAddress(m_gameLib, "CreateGame"));
    m_fnDestroy = reinterpret_cast<FnDestroy>(GetProcAddress(m_gameLib, "DestroyGame"));

    if (!m_fnCreate || !m_fnDestroy) {
        printf("Scripting: could not resolve CreateGame/DestroyGame in %s\n", path);
        FreeLibrary(m_gameLib);
        m_gameLib = nullptr;
        m_fnCreate = nullptr;
        m_fnDestroy = nullptr;
        return false;
    }

    m_gameModule = m_fnCreate();
    if (!m_gameModule) {
        printf("Scripting: CreateGame() returned nullptr\n");
        FreeLibrary(m_gameLib);
        m_gameLib = nullptr;
        return false;
    }

    strncpy_s(m_loadedPath, sizeof(m_loadedPath), path, _TRUNCATE);
    return true;
}

void ScriptingModule::UnloadDLL() {
    if (m_gameModule && m_fnDestroy) m_fnDestroy(m_gameModule);

    m_gameModule = nullptr;
    m_fnCreate = nullptr;
    m_fnDestroy = nullptr;

    if (m_gameLib) {
        FreeLibrary(m_gameLib);
        m_gameLib = nullptr;
    }
}

void ScriptingModule::MakeTempPath(char* outBuf, uint32_t bufSize) const {
    // Build:  <dir>\game_<tick>.dll
    // e.g.   C:\bin\game_18374684.dll
    // Using GetTickCount64 gives a unique-enough suffix for a dev tool.

    // Extract the directory from m_sourcePath
    char dir[MAX_PATH] = {};
    strncpy_s(dir, sizeof(dir), m_sourcePath, _TRUNCATE);

    // Find the last backslash or forward slash
    char* lastSep = nullptr;
    for (char* p = dir; *p; ++p) if (*p == '\\' || *p == '/') lastSep = p;

    if (lastSep) *(lastSep + 1) = '\0'; // truncate to directory
    else dir[0] = '\0'; // no directory — use current

    sprintf_s(outBuf, bufSize, "%sgame_%llu.dll", dir, GetTickCount64());
}

FILETIME ScriptingModule::GetLastWriteTime(const char* path) {
    FILETIME ft = {};
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &data)) ft = data.ftLastWriteTime;
    return ft;
}

DWORD ScriptingModule::WatcherThreadProc(void* param) {
    auto* self = static_cast<ScriptingModule*>(param);

    while (!self->m_watcherStop.load()) {
        Sleep(500);

        if (self->m_sourcePath[0] == '\0') continue;

        FILETIME current = GetLastWriteTime(self->m_sourcePath);

        FILETIME baseline = UnpackFileTime(self->m_lastWriteTime.load());
        if (CompareFileTime(&current, &baseline) != 0) {
            self->m_reloadPending.store(true);
            self->m_lastWriteTime.store(PackFileTime(current));
            printf("Scripting: change detected in %s — reload queued\n", self->m_sourcePath);
        }
    }

    return 0;
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IScripting* CreateScripting() { return new ScriptingModule(); }

extern "C" __declspec(dllexport) void DestroyScripting(IScripting* s) { delete s; }
