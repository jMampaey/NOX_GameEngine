#pragma once

#include "event_bus.hpp"
#include "event_queue.hpp"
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
// (.noxmesh, .noxtex), and enqueues an AssetUpdatedEvent for delivery on the
// main thread.
//
// Threading model — queue-and-drain:
//   The watcher thread NEVER calls EventBus::Publish directly because EventBus
//   is not thread-safe. Instead it enqueues events into EventQueue<32>, a
//   CRITICAL_SECTION-protected ring buffer in shared/include/event_queue.hpp.
//   The main thread calls FlushEvents(EventBus*) once per frame (before
//   BeginFrame) to drain the queue and dispatch all pending events.
//   Subscribers are therefore always invoked on the main thread, which means
//   Subscribe/Unsubscribe inside a callback is safe.
//
// Mirrors the ScriptingModule file watcher pattern: FILETIME polling on a
// dedicated thread, atomic flags for cross-thread communication.
//
// Usage:
//   AssetWatcher watcher;
//   watcher.Init("assets/", "assets/", nullptr);
//   // top of each frame:
//   watcher.FlushEvents(&eventBus);
//   // ... editor runs ...
//   watcher.Shutdown();

class AssetWatcher {
public:
    AssetWatcher() = default;
    ~AssetWatcher() { Shutdown(); }

    // Non-copyable
    AssetWatcher(const AssetWatcher&)            = delete;
    AssetWatcher& operator=(const AssetWatcher&) = delete;

    // Start watching sourceDir for source assets, writing cooked output to outputDir.
    // eventBus parameter is accepted for API compatibility but no longer stored —
    // call FlushEvents(bus) each frame instead.
    // pollMs — how often to poll, in milliseconds (default 500)
    bool Init(const char* sourceDir, const char* outputDir, EventBus* eventBus, uint32_t pollMs = 500);

    // Stop the watcher thread and join it. Safe to call multiple times.
    void Shutdown();

    // Manually trigger a cook of all assets in the watched directory.
    // Safe to call from the main thread at any time after Init.
    void RecookAll();

    // Drain the internal event queue and dispatch all pending events onto bus.
    // Must be called from the main thread once per frame, before BeginFrame.
    void FlushEvents(EventBus* bus) { m_queue.FlushTo(bus); }

private:
    bool CookObj(const char* objPath, char* outPath, uint32_t outBufSize);
    bool CookTexture(const char* imgPath, char* outPath, uint32_t outBufSize);
    void ScanAndCook();
    void ScanPattern(const char* ext, const char* cookedExt, bool forceAll,
                     bool (AssetWatcher::*cookFn)(const char*, char*, uint32_t));
    static DWORD WINAPI WatcherThreadProc(void* param);

    // ── State ──────────────────────────────────────────────────────────────
    char      m_sourceDir[MAX_PATH] = {};
    char      m_outputDir[MAX_PATH] = {};
    uint32_t  m_pollMs              = 500;

    HANDLE            m_thread    = nullptr;
    std::atomic<bool> m_stop      = false;
    std::atomic<bool> m_recookAll = false;

    EventQueue<32>    m_queue;
};