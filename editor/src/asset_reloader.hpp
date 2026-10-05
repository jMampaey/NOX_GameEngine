#pragma once

#include "event_bus.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "material_asset_registry.hpp"

// ── AssetReloader ──────────────────────────────────────────────────────────
//
// Keeps the asset registries in step with the asset watcher: on
// EVENT_ASSET_UPDATED (a re-cook) and EVENT_ASSET_ADDED (a new asset, which
// may be one the scene asked for before it existed) it marks the matching
// registry entry stale, and the registry reloads it at its next FlushPending.
// MarkStale ignores IDs a registry never registered, so unrelated assets cost
// nothing.
//
// This used to live in GameModule. The editor owns the scene now (Phase 14,
// Decision 7), so hot reload must work with no game loaded, or while game.dll
// is being reloaded (Revision 2).
//
// Main thread only (events are delivered by AssetWatcher::FlushEvents).

class AssetReloader {
public:
    AssetReloader() = default;
    ~AssetReloader() { Shutdown(); }

    AssetReloader(const AssetReloader&)            = delete; // the bus holds a pointer to this
    AssetReloader& operator=(const AssetReloader&) = delete;

    // materials: the Phase 19 material cache (optional until every caller has one)
    void Init(EventBus* bus, MeshRegistry* meshes, TextureRegistry* textures,
              MaterialAssetRegistry* materials = nullptr);
    void Shutdown();

private:
    static void OnUpdated(const void* data, void* user);
    static void OnAdded(const void* data, void* user);
    void MarkStale(const AssetID& id, AssetType type) const;

    EventBus*        m_bus      = nullptr;
    MeshRegistry*    m_meshes   = nullptr;
    TextureRegistry* m_textures = nullptr;
    MaterialAssetRegistry* m_materials = nullptr;
};