#pragma once

#include "types.hpp"
#include "i_renderer.hpp"

// ── MeshRegistry ───────────────────────────────────────────────────────────
//
// Maps cooked .noxmesh paths to GPU handles. Centralises all mesh lifetime
// management so game code never touches MeshHandle directly.
//
// Thread safety:
//   Load / Get / FlushPending — call from the main/game thread only.
//   MarkStale                 — safe to call from any thread (e.g. asset
//                               watcher thread); uses no locks but the write
//                               is a single bool store (atomic on x64).
//
// Usage:
//   // Init
//   MeshHandle cube = registry.Load("assets/cube.noxmesh", renderer);
//
//   // Asset watcher callback (any thread)
//   registry.MarkStale("assets/cube.noxmesh");
//
//   // Top of Update — before any DrawMesh calls
//   registry.FlushPending(renderer);
//
//   // Draw
//   MeshHandle h = registry.Get("assets/cube.noxmesh");
//   if (h != INVALID_MESH) renderer->DrawMesh(h, world);

constexpr uint32_t MESH_REGISTRY_CAPACITY = 64;

class MeshRegistry {
public:
    MeshRegistry() = default;
    ~MeshRegistry() = default;

    // Non-copyable
    MeshRegistry(const MeshRegistry&)            = delete;
    MeshRegistry& operator=(const MeshRegistry&) = delete;

    // Load a .noxmesh from disk and register it. Returns INVALID_MESH on
    // failure. If the path is already registered, returns the existing handle.
    MeshHandle Load(const char* path, IRenderer* renderer);

    // Returns the current handle for a path, or INVALID_MESH if not found.
    // Call after FlushPending to get the latest handle.
    MeshHandle Get(const char* path) const;

    // Mark a path as stale — safe to call from the asset watcher thread.
    // The reload happens on the next FlushPending call.
    void MarkStale(const char* path);

    // Reload all stale entries. Call once per frame at the top of Update,
    // before any DrawMesh calls, to ensure the GPU is not mid-frame.
    void FlushPending(IRenderer* renderer);

    // Unload a single mesh by path and release its GPU handle.
    // Use this when a subsystem (e.g. game.dll) wants to release only the
    // assets it owns without tearing down the entire registry.
    // No-op if path is not registered.
    void Unload(const char* path, IRenderer* renderer);

    // Destroy all mesh handles and clear the registry.
    // Call only from the owner of the registry (e.g. EditorApp teardown).
    void Shutdown(IRenderer* renderer);

private:
    // Normalize backslashes to forward slashes in-place
    static void NormalizePath(char* path);

    // Find entry index by path. Returns k_mesh_registry_capacity if not found.
    uint32_t Find(const char* path) const;

    struct Entry {
        char       path[256]     = {};
        MeshHandle handle        = INVALID_MESH;
        bool       pendingReload = false;
        bool       occupied      = false;
    };

    Entry    m_entries[MESH_REGISTRY_CAPACITY] = {};
    uint32_t m_count = 0;
};