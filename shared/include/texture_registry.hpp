#pragma once

#include "types.hpp"
#include "i_renderer.hpp"

// ── TextureRegistry ────────────────────────────────────────────────────────
//
// Maps cooked .noxtex paths to GPU handles. Centralises all texture lifetime
// management so game code never touches TextureHandle directly.
//
// Thread safety:
//   Load / Get / FlushPending — call from the main/game thread only.
//   MarkStale                 — safe to call from any thread (e.g. asset
//                               watcher thread); uses no locks but the write
//                               is a single bool store (atomic on x64).
//
// Usage:
//   // Init
//   TextureHandle brick = registry.Load("assets/brick.noxtex", renderer);
//
//   // Asset watcher callback (any thread)
//   registry.MarkStale("assets/brick.noxtex");
//
//   // Top of Update — before any DrawMesh calls
//   registry.FlushPending(renderer);
//
//   // Draw
//   TextureHandle h = registry.Get("assets/brick.noxtex");
//   renderer->DrawMesh(mesh, world, Material{h});

constexpr uint32_t k_texture_registry_capacity = 256;

class TextureRegistry {
public:
    TextureRegistry() = default;
    ~TextureRegistry() = default;

    // Non-copyable
    TextureRegistry(const TextureRegistry&)            = delete;
    TextureRegistry& operator=(const TextureRegistry&) = delete;

    // Load a .noxtex from disk and register it. Returns INVALID_TEXTURE on
    // failure. If the path is already registered, returns the existing handle.
    TextureHandle Load(const char* path, IRenderer* renderer);

    // Returns the current handle for a path, or INVALID_TEXTURE if not found.
    TextureHandle Get(const char* path) const;

    // Mark a path as stale — safe to call from the asset watcher thread.
    // The reload happens on the next FlushPending call.
    void MarkStale(const char* path);

    // Reload all stale entries. Call once per frame before any DrawMesh calls.
    void FlushPending(IRenderer* renderer);

    // Unload a single texture by path and release its GPU handle.
    // Use this when a subsystem (e.g. game.dll) wants to release only the
    // assets it owns without tearing down the entire registry.
    // No-op if path is not registered.
    void Unload(const char* path, IRenderer* renderer);

    // Destroy all texture handles and clear the registry.
    // Call only from the owner of the registry (e.g. EditorApp teardown).
    void Shutdown(IRenderer* renderer);

    // Iterate all loaded entries. Callback receives (path, handle) for each.
    // Safe to call from the main thread; do not call Load/MarkStale inside cb.
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        for (uint32_t i = 0; i < k_texture_registry_capacity; ++i) {
            if (m_entries[i].occupied)
                fn(m_entries[i].path, m_entries[i].handle);
        }
    }

private:
    static void NormalizePath(char* path);
    uint32_t Find(const char* path) const;

    struct Entry {
        char          path[256]     = {};
        TextureHandle handle        = INVALID_TEXTURE;
        bool          pendingReload = false;
        bool          occupied      = false;
    };

    Entry    m_entries[k_texture_registry_capacity] = {};
    uint32_t m_count = 0;
};