#pragma once

#include "event_bus.hpp"
#include "obj_parser.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <atomic>
#include <cstdint>

// ── AssetWatcher ───────────────────────────────────────────────────────────
//
// Background thread that polls a source asset directory for new or modified
// source assets (.obj, .png, .jpg, .tga), cooks them to binary format
// (.noxmesh, .noxtex), and publishes an AssetUpdatedEvent on the EventBus
// so the game module can reload the asset.
//
// Mirrors the ScriptingModule file watcher pattern: FILETIME polling on a
// dedicated thread, atomic flags for cross-thread communication.
//
// Usage:
//   AssetWatcher watcher;
//   watcher.Init("assets/", &eventBus);
//   // ... editor runs ...
//   watcher.Shutdown();

class AssetWatcher {
public:
    AssetWatcher() = default;
    ~AssetWatcher() { Shutdown(); }

    // Non-copyable
    AssetWatcher(const AssetWatcher&)            = delete;
    AssetWatcher& operator=(const AssetWatcher&) = delete;

    // Start watching sourceDir for .obj files, writing cooked .noxmesh to outputDir.
    // sourceDir   — path to the directory containing source .obj files
    // outputDir   — path to the directory to write cooked .noxmesh files into
    // eventBus    — bus to publish AssetUpdatedEvent on (must outlive AssetWatcher)
    // pollMs      — how often to poll, in milliseconds (default 500)
    bool Init(const char* sourceDir, const char* outputDir, EventBus* eventBus, uint32_t pollMs = 500);

    // Stop the watcher thread and join it. Safe to call multiple times.
    void Shutdown();

    // Manually trigger a cook of all assets in the watched directory.
    // Safe to call from the main thread at any time after Init.
    void RecookAll();

private:
    // Cooks a single .obj file to a .noxmesh in m_outputDir.
    bool CookObj(const char* objPath, char* outPath, uint32_t outBufSize);

    // Cooks a single image file (.png/.jpg/.tga) to a .noxtex in m_outputDir.
    bool CookTexture(const char* imgPath, char* outPath, uint32_t outBufSize);

    // Scan sourceDir, cook any asset whose cooked output is missing or stale.
    void ScanAndCook();

    // Helper — scan for one extension pattern, cook stale files, notify bus.
    void ScanPattern(const char* ext, const char* cookedExt, bool forceAll,
                     bool (AssetWatcher::*cookFn)(const char*, char*, uint32_t));

    static DWORD WINAPI WatcherThreadProc(void* param);

    // ── State ──────────────────────────────────────────────────────────────
    char         m_sourceDir[MAX_PATH] = {};
    char         m_outputDir[MAX_PATH] = {};
    EventBus*    m_eventBus            = nullptr;
    uint32_t     m_pollMs              = 500;

    HANDLE               m_thread      = nullptr;
    std::atomic<bool>    m_stop        = false;
    std::atomic<bool>    m_recookAll   = false;
};