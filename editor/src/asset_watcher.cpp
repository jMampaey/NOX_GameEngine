#include "asset_watcher.hpp"
#include "asset_events.hpp"
#include "cooker.hpp"

#include <cstdio>
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

static uint64_t PackFiletime(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

static uint64_t GetFileWriteTime(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) return 0;
    return PackFiletime(data.ftLastWriteTime);
}

static void FileNameWithNewExt(const char* src, const char* newExt, char* out, uint32_t outSize) {
    const char* name = src;
    for (const char* p = src; *p; ++p) if (*p == '\\' || *p == '/') name = p + 1;
    strncpy_s(out, outSize, name, outSize - 1);
    char* dot = strrchr(out, '.');
    if (dot) strncpy_s(dot, outSize - static_cast<uint32_t>(dot - out), newExt, outSize - 1);
    else strncat_s(out, outSize, newExt, outSize - 1);
}

static bool EndsWithI(const char* str, const char* suffix) {
    const size_t slen = strlen(str);
    const size_t xlen = strlen(suffix);
    if (xlen > slen) return false;
    return _stricmp(str + slen - xlen, suffix) == 0;
}

// ── AssetWatcher ───────────────────────────────────────────────────────────

bool AssetWatcher::Init(const char* sourceDir, const char* outputDir, EventBus* /*eventBus*/, const uint32_t pollMs) {
    if (!sourceDir || !outputDir) return false;

    strncpy_s(m_sourceDir, sizeof(m_sourceDir), sourceDir, sizeof(m_sourceDir) - 1);
    strncpy_s(m_outputDir, sizeof(m_outputDir), outputDir, sizeof(m_outputDir) - 1);
    m_pollMs    = pollMs;
    m_stop      = false;
    m_recookAll = false;

    ScanAndCook();

    m_thread = CreateThread(nullptr, 0, WatcherThreadProc, this, 0, nullptr);
    return m_thread != nullptr;
}

void AssetWatcher::Shutdown() {
    if (!m_thread) return;
    m_stop = true;
    const DWORD result = WaitForSingleObject(m_thread, 5000);
    if (result == WAIT_OBJECT_0) {
        CloseHandle(m_thread);
    } else {
        // Thread did not stop in time — do not close the handle.
        // Closing a handle to a still-running thread does not stop it;
        // it just makes the handle invalid while the thread continues
        // executing against freed memory. Leave the handle open and warn.
        printf("[AssetWatcher] Shutdown: watcher thread did not stop within 5s\n");
    }
    m_thread = nullptr;
}

void AssetWatcher::RecookAll() { m_recookAll = true; }

// ── Cook wrappers ──────────────────────────────────────────────────────────
// Thin wrappers around the shared functions in cooker.cpp.
// They build the output path from m_outputDir and delegate all cook logic.

bool AssetWatcher::CookObj(const char* objPath, char* outNoxPath, const uint32_t outBufSize) {
    char noxName[MAX_PATH];
    FileNameWithNewExt(objPath, ".noxmesh", noxName, sizeof(noxName));
    snprintf(outNoxPath, outBufSize, "%s\\%s", m_outputDir, noxName);
    // TRANSITIONAL (Phase 13): cooked files stay path-named, with no AssetID in
    // the header, until Step 3 gives the watcher the UUID table
    return CookMesh(objPath, INVALID_ASSET, outNoxPath);
}

bool AssetWatcher::CookTexture(const char* imgPath, char* outNoxPath, const uint32_t outBufSize) {
    char texName[MAX_PATH];
    FileNameWithNewExt(imgPath, ".noxtex", texName, sizeof(texName));
    snprintf(outNoxPath, outBufSize, "%s\\%s", m_outputDir, texName);
    // TRANSITIONAL (Phase 13): see CookObj
    return ::CookTexture(imgPath, INVALID_ASSET, outNoxPath);
}

// ── Scan and cook stale assets ─────────────────────────────────────────────

void AssetWatcher::ScanPattern(const char* ext, const char* cookedExt, const bool forceAll,
                                bool (AssetWatcher::*cookFn)(const char*, char*, uint32_t)) {
    char searchPath[MAX_PATH];
    snprintf(searchPath, sizeof(searchPath), "%s\\*%s", m_sourceDir, ext);

    WIN32_FIND_DATAA findData = {};
    HANDLE hFind = FindFirstFileA(searchPath, &findData);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!EndsWithI(findData.cFileName, ext)) continue;

        char srcPath[MAX_PATH];
        snprintf(srcPath, sizeof(srcPath), "%s\\%s", m_sourceDir, findData.cFileName);

        char cookedName[MAX_PATH];
        FileNameWithNewExt(findData.cFileName, cookedExt, cookedName, sizeof(cookedName));
        char cookedPath[MAX_PATH];
        snprintf(cookedPath, sizeof(cookedPath), "%s\\%s", m_outputDir, cookedName);

        const uint64_t srcTime    = PackFiletime(findData.ftLastWriteTime);
        const uint64_t cookedTime = GetFileWriteTime(cookedPath);
        const bool stale = forceAll || (cookedTime == 0) || (srcTime > cookedTime);

        if (!stale) continue;

        char outPath[MAX_PATH] = {};
        if (!(this->*cookFn)(srcPath, outPath, sizeof(outPath))) continue;

        // Do NOT call EventBus::Publish here — this runs on the watcher thread
        // and EventBus is not thread-safe. Enqueue instead; the main thread
        // drains and dispatches via FlushEvents() at the top of each frame.
        AssetUpdatedEvent evt = {};
        strncpy_s(evt.path, sizeof(evt.path), outPath, sizeof(evt.path) - 1);
        m_queue.Enqueue(EVENT_ASSET_UPDATED, &evt, sizeof(evt));

    } while (FindNextFileA(hFind, &findData));

    FindClose(hFind);
}

void AssetWatcher::ScanAndCook() {
    const bool forceAll = m_recookAll.exchange(false);

    ScanPattern(".obj",  ".noxmesh", forceAll, &AssetWatcher::CookObj);
    ScanPattern(".png",  ".noxtex",  forceAll, &AssetWatcher::CookTexture);
    ScanPattern(".jpg",  ".noxtex",  forceAll, &AssetWatcher::CookTexture);
    ScanPattern(".jpeg", ".noxtex",  forceAll, &AssetWatcher::CookTexture);
    ScanPattern(".tga",  ".noxtex",  forceAll, &AssetWatcher::CookTexture);
}

// ── Watcher thread ─────────────────────────────────────────────────────────

DWORD WINAPI AssetWatcher::WatcherThreadProc(void* param) {
    auto* self = static_cast<AssetWatcher*>(param);
    while (!self->m_stop) {
        Sleep(self->m_pollMs);
        if (self->m_stop) break;
        self->ScanAndCook();
    }
    return 0;
}