#include "asset_watcher.hpp"
#include "asset_events.hpp"

#include <cstdio>
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

// Pack a FILETIME into a uint64_t for easy comparison
static uint64_t PackFiletime(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

// Get the last-write time of a file. Returns 0 if the file doesn't exist.
static uint64_t GetFileWriteTime(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) return 0;
    return PackFiletime(data.ftLastWriteTime);
}

// Strips the directory and replaces the extension.
// e.g. src="editor/src/assets/cube.obj", newExt=".noxmesh" -> out="cube.noxmesh"
static void FileNameWithNewExt(const char* src, const char* newExt, char* out, uint32_t outSize) {
    // Find the filename part (after last backslash or forward slash)
    const char* name = src;
    for (const char* p = src; *p; ++p) if (*p == '\\' || *p == '/') name = p + 1;

    strncpy_s(out, outSize, name, outSize - 1);

    // Replace extension
    char* dot = strrchr(out, '.');
    if (dot) strncpy_s(dot, outSize - static_cast<uint32_t>(dot - out), newExt, outSize - 1);
    else strncat_s(out, outSize, newExt, outSize - 1);
}

// Check whether a string ends with a given suffix (case-insensitive)
static bool EndsWithI(const char* str, const char* suffix) {
    const size_t slen = strlen(str);
    const size_t xlen = strlen(suffix);
    if (xlen > slen) return false;
    return _stricmp(str + slen - xlen, suffix) == 0;
}

// ── AssetWatcher ───────────────────────────────────────────────────────────

bool AssetWatcher::Init(const char* sourceDir, const char* outputDir, EventBus* eventBus, const uint32_t pollMs) {
    if (!sourceDir || !outputDir || !eventBus) return false;

    strncpy_s(m_sourceDir, sizeof(m_sourceDir), sourceDir, sizeof(m_sourceDir) - 1);
    strncpy_s(m_outputDir, sizeof(m_outputDir), outputDir, sizeof(m_outputDir) - 1);
    m_eventBus = eventBus;
    m_pollMs = pollMs;
    m_stop = false;
    m_recookAll = false;

    // Initial cook pass on startup — cook anything stale
    ScanAndCook();

    m_thread = CreateThread(nullptr, 0, WatcherThreadProc, this, 0, nullptr);
    return m_thread != nullptr;
}

void AssetWatcher::Shutdown() {
    if (!m_thread) return;
    m_stop = true;
    WaitForSingleObject(m_thread, 5000);
    CloseHandle(m_thread);
    m_thread = nullptr;
}

void AssetWatcher::RecookAll() { m_recookAll = true; }

// ── Cook a single .obj ─────────────────────────────────────────────────────

bool AssetWatcher::CookObj(const char* objPath, char* outNoxPath, const uint32_t outBufSize) {
    // Build output path: strip directory from objPath, swap extension, prepend m_outputDir.
    // e.g. "editor/src/assets/cube.obj" -> "assets/cube.noxmesh"
    char noxName[MAX_PATH];
    FileNameWithNewExt(objPath, ".noxmesh", noxName, sizeof(noxName));
    snprintf(outNoxPath, outBufSize, "%s\\%s", m_outputDir, noxName);

    ObjParser parser;
    if (!parser.Parse(objPath)) {
        fprintf(stderr, "[AssetWatcher] failed to parse '%s'\n", objPath);
        return false;
    }

    FILE* f = nullptr;
    if (fopen_s(&f, outNoxPath, "wb") != 0 || !f) {
        fprintf(stderr, "[AssetWatcher] cannot write '%s'\n", outNoxPath);
        return false;
    }

    NoxMeshHeader header;
    header.magic = NOX_MESH_MAGIC;
    header.version = NOX_MESH_VERSION;
    header.vertexCount = parser.vertexCount;
    header.indexCount = parser.indexCount;

    bool ok = true;
    ok = ok && (fwrite(&header, sizeof(header), 1, f) == 1);
    ok = ok && (fwrite(parser.vertices, sizeof(Vertex), parser.vertexCount, f) == parser.vertexCount);
    ok = ok && (fwrite(parser.indices, sizeof(uint32_t), parser.indexCount, f) == parser.indexCount);
    fclose(f);

    if (!ok) {
        fprintf(stderr, "[AssetWatcher] failed to write '%s'\n", outNoxPath);
        return false;
    }

    fprintf(stdout, "[AssetWatcher] cooked '%s' -> '%s'\n", objPath, outNoxPath);
    return true;
}

// ── Scan and cook stale assets ─────────────────────────────────────────────

void AssetWatcher::ScanAndCook() {
    char searchPath[MAX_PATH];
    snprintf(searchPath, sizeof(searchPath), "%s\\*.obj", m_sourceDir);

    WIN32_FIND_DATAA findData = {};
    HANDLE hFind = FindFirstFileA(searchPath, &findData);
    if (hFind == INVALID_HANDLE_VALUE) return;

    const bool forceAll = m_recookAll.exchange(false);

    do {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!EndsWithI(findData.cFileName, ".obj")) continue;

        // Full path to source .obj
        char objPath[MAX_PATH];
        snprintf(objPath, sizeof(objPath), "%s\\%s", m_sourceDir, findData.cFileName);

        // Expected output .noxmesh path (in m_outputDir)
        char noxName[MAX_PATH];
        FileNameWithNewExt(findData.cFileName, ".noxmesh", noxName, sizeof(noxName));
        char noxPath[MAX_PATH];
        snprintf(noxPath, sizeof(noxPath), "%s\\%s", m_outputDir, noxName);

        // Cook if forced, noxmesh missing, or obj is newer than noxmesh
        const uint64_t objTime = PackFiletime(findData.ftLastWriteTime);
        const uint64_t noxTime = GetFileWriteTime(noxPath);
        const bool stale = forceAll || (noxTime == 0) || (objTime > noxTime);

        if (!stale) continue;

        char outPath[MAX_PATH] = {};
        if (!CookObj(objPath, outPath, sizeof(outPath))) continue;

        // Notify listeners
        AssetUpdatedEvent evt = {};
        strncpy_s(evt.path, sizeof(evt.path), outPath, sizeof(evt.path) - 1);
        fprintf(stdout, "[AssetWatcher] publishing on bus %p path='%s'\n", static_cast<void*>(m_eventBus), outPath);
        m_eventBus->Publish(EVENT_ASSET_UPDATED, &evt);
    }
    while (FindNextFileA(hFind, &findData));

    FindClose(hFind);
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
