#include "scripting_module.hpp"
#include "component_registry.hpp"
#include "component_layout.hpp"

#include <atomic>
#include <cstdio>

// ── FILETIME <-> uint64_t packing helpers ──────────────────────────────────
static uint64_t PackFileTime(const FILETIME ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

static FILETIME UnpackFileTime(const uint64_t v) {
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

bool ScriptingModule::LoadGame(const char* path, const GameContext& ctx) {
    if (!path || path[0] == '\0') {
        printf("Scripting: LoadGame called with empty path\n");
        return false;
    }

    // Store the context so ReloadGame can forward it to the new module
    m_context = ctx;

    // Stash the source path so the watcher knows what to poll
    strncpy_s(m_sourcePath, sizeof(m_sourcePath), path, _TRUNCATE);

    // Record the current write time as the baseline so the watcher doesn't
    // immediately trigger a reload on first load
    m_lastWriteTime.store(PackFileTime(GetLastWriteTime(m_sourcePath)));

    // Copy to a temp file and load the copy
    StagedDLL staged;
    DWORD     error = 0;
    if (!StageDLL(&staged, &error)) {
        printf("Scripting: could not load %s (error %lu)\n", m_sourcePath, error);
        return false;
    }
    if (!ActivateDLL(staged)) return false;

    // Start the file watcher thread if it isn't running yet
    if (!m_watcherThread) {
        m_watcherStop.store(false);
        m_watcherThread = CreateThread(nullptr, 0, WatcherThreadProc, this, 0, nullptr);
    }

    return true;
}

void ScriptingModule::UnloadGame() {
    m_retryAtMs  = 0;
    m_retryCount = 0;
    if (!m_gameModule) return;

    m_gameModule->Shutdown();
    UnloadDLL();

    // Delete the temp copy — it's no longer needed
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

    // ── 1. Stage the new DLL while the current game keeps running ─────────
    StagedDLL staged;
    DWORD     error = 0;
    if (!StageDLL(&staged, &error)) {
        if (++m_retryCount <= kMaxRetries) {
            m_retryAtMs = GetTickCount64() + kRetryDelayMs;
            printf("Scripting: new %s not ready yet (error %lu) - keeping the current game, retrying in %llu ms "
                   "(attempt %u/%u)\n",
                   m_sourcePath, error, static_cast<unsigned long long>(kRetryDelayMs), m_retryCount, kMaxRetries);
        } else {
            m_retryAtMs  = 0;
            m_retryCount = 0;
            printf("Scripting: giving up on reloading %s after %u attempts (error %lu) - the current game keeps "
                   "running; rebuild to try again\n", m_sourcePath, kMaxRetries, error);
            if (m_reloadFailedCallback) {
                char reason[128];
                snprintf(reason, sizeof(reason), "Could not load the new DLL (error %lu). The old game keeps running.",
                         error);
                m_reloadFailedCallback(m_reloadFailedUserData, reason);
            }
        }
        return;
    }
    m_retryAtMs  = 0;
    m_retryCount = 0;

    // ── 2. The new DLL is loaded: now retire the old game ─────────────────
    StateBlob blob = {};
    if (m_gameModule) {
        // Last moment the old game's components are registered and in the
        // scene: the editor snapshots them by field name (Phase 17, Step 6)
        if (m_beforeUnloadCallback) m_beforeUnloadCallback(m_beforeUnloadUserData);

        m_gameModule->SaveState(blob);
        m_gameModule->Shutdown();
        UnloadDLL();

        // Clean up the old temp copy
        if (m_loadedPath[0] != '\0') {
            DeleteFileA(m_loadedPath);
            m_loadedPath[0] = '\0';
        }
    }

    // ── 3. Start the new game and hand it the state ───────────────────────
    if (!ActivateDLL(staged)) {
        printf("Scripting: reload failed - the new game did not start; no game runs until the next change\n");
        if (m_reloadFailedCallback)
            m_reloadFailedCallback(m_reloadFailedUserData,
                                   "The new game did not start. No game runs until the next rebuild.");
        return;
    }
    if (blob.size > 0) m_gameModule->LoadState(blob);

    // Update the write-time baseline so the watcher doesn't re-fire
    m_lastWriteTime.store(PackFileTime(GetLastWriteTime(m_sourcePath)));

    printf("Scripting: reload complete (%u bytes of state preserved)\n", blob.size);

    if (m_reloadCallback) m_reloadCallback(m_reloadUserData);
}

IGameModule* ScriptingModule::GetGame() { return m_gameModule; }

void ScriptingModule::SetReloadFailedCallback(const ReloadFailedCallback callback, void* userData) {
    m_reloadFailedCallback = callback;
    m_reloadFailedUserData = userData;
}

void ScriptingModule::SetBeforeUnloadCallback(const BeforeUnloadCallback callback, void* userData) {
    m_beforeUnloadCallback = callback;
    m_beforeUnloadUserData = userData;
}

void ScriptingModule::SetReloadCallback(const ReloadCallback callback, void* userData) {
    m_reloadCallback = callback;
    m_reloadUserData = userData;
}

void ScriptingModule::Tick() {
    // The watcher thread sets this flag; we do the actual reload here on
    // the main thread so D3D12 and ImGui are never touched from a worker
    if (m_reloadPending.exchange(false)) {
        m_retryCount = 0; // a fresh change starts a fresh series of retries
        ReloadGame();
        return;
    }

    // A reload that found game.dll not ready yet (still being linked)
    if (m_retryAtMs != 0 && GetTickCount64() >= m_retryAtMs) {
        m_retryAtMs = 0;
        ReloadGame();
    }
}

// ── Helpers ────────────────────────────────────────────────────────────────

bool ScriptingModule::StageDLL(StagedDLL* out, DWORD* outError) const {
    *out      = {};
    *outError = 0;
    MakeTempPath(out->path, sizeof(out->path));

    if (!CopyFileA(m_sourcePath, out->path, FALSE)) {
        *outError = GetLastError();
        DeleteFileA(out->path); // a partial copy, if any
        return false;
    }

    out->lib = LoadLibraryA(out->path);
    if (!out->lib) {
        *outError = GetLastError();
        DeleteFileA(out->path);
        return false;
    }

    out->create  = reinterpret_cast<FnCreate>(GetProcAddress(out->lib, "CreateGame"));
    out->destroy = reinterpret_cast<FnDestroy>(GetProcAddress(out->lib, "DestroyGame"));
    if (!out->create || !out->destroy) {
        *outError = ERROR_PROC_NOT_FOUND;
        printf("Scripting: could not resolve CreateGame/DestroyGame in %s\n", out->path);
        FreeLibrary(out->lib);
        DeleteFileA(out->path);
        *out = {};
        return false;
    }
    return true;
}

bool ScriptingModule::ActivateDLL(const StagedDLL& staged) {
    m_gameLib   = staged.lib;
    m_fnCreate  = staged.create;
    m_fnDestroy = staged.destroy;

    m_gameModule = m_fnCreate();
    if (!m_gameModule) {
        printf("Scripting: CreateGame() returned nullptr\n");
        UnloadDLL();
        DeleteFileA(staged.path);
        return false;
    }

    // Forward the stored context to the new module
    if (!m_gameModule->Init(m_context)) {
        printf("Scripting: IGameModule::Init() failed\n");
        UnloadDLL();
        DeleteFileA(staged.path);
        return false;
    }

    // The scene kept the game's components as bytes across the reload; drop
    // any type whose struct the new game.dll changed (Phase 17, Step 3)
    if (m_context.scene && m_context.components)
        DropMismatchedComponentTypes(*m_context.scene, *m_context.components);

    strncpy_s(m_loadedPath, sizeof(m_loadedPath), staged.path, _TRUNCATE);
    printf("Scripting: loaded %s\n", staged.path);
    return true;
}

void ScriptingModule::UnloadDLL() {
    // The registry borrows each game component's ComponentInfo — name, fields
    // and function pointers all live in game.dll. Remove them while the DLL is
    // still mapped; after FreeLibrary they would dangle (Phase 17, Step 2).
    if (m_context.components) {
        const uint32_t removed = m_context.components->UnregisterAllOwnedBy(ComponentOwner::Game);
        if (removed > 0) printf("Scripting: unregistered %u game component(s)\n", removed);
    }

    if (m_gameModule && m_fnDestroy) m_fnDestroy(m_gameModule);

    m_gameModule = nullptr;
    m_fnCreate = nullptr;
    m_fnDestroy = nullptr;

    if (m_gameLib) {
        FreeLibrary(m_gameLib);
        m_gameLib = nullptr;
    }
}

void ScriptingModule::MakeTempPath(char* outBuf, const uint32_t bufSize) const {
    char dir[MAX_PATH] = {};
    strncpy_s(dir, sizeof(dir), m_sourcePath, _TRUNCATE);

    char* lastSep = nullptr;
    for (char* p = dir; *p; ++p) if (*p == '\\' || *p == '/') lastSep = p;

    if (lastSep) *(lastSep + 1) = '\0';
    else dir[0] = '\0';

    // Tick count + a counter: the new DLL is now staged while the old copy is
    // still loaded, so two copies made in the same millisecond must not collide
    static std::atomic<uint32_t> counter{0};
    sprintf_s(outBuf, bufSize, "%sgame_%llu_%u.dll", dir, GetTickCount64(), counter.fetch_add(1));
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