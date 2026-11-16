#pragma once

#include "animation_assets.hpp"
#include "environment_registry.hpp"
#include "event_bus.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"

#include <functional>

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
// Skeletons and animation clips (Skeletal animation, step 3) reload the same
// way once SetAnimationRegistries gave their registries: re-importing a model
// updates a playing animation without a restart. AnimationSystem looks the
// data up every frame, so it picks the new version up by itself.
//
// Main thread only (events are delivered by AssetWatcher::FlushEvents).

class AssetReloader {
public:
    AssetReloader() = default;
    ~AssetReloader() { Shutdown(); }

    AssetReloader(const AssetReloader&)            = delete; // the bus holds a pointer to this
    AssetReloader& operator=(const AssetReloader&) = delete;

    // materials: optional (Phase 19)
    void Init(EventBus* bus, MeshRegistry* meshes, TextureRegistry* textures,
              MaterialRegistry* materials = nullptr);
    void Shutdown();

    // Skeletal animation: the registries skeleton and clip events reload.
    // Optional; either may be null
    void SetAnimationRegistries(SkeletonRegistry* skeletons, AnimationClipRegistry* clips) {
        m_skeletons = skeletons;
        m_clips     = clips;
    }

    // HDR environment maps: re-cooked .hdr files reload. Optional
    void SetEnvironmentRegistry(EnvironmentRegistry* environments) { m_environments = environments; }

    // A material this returns true for is NOT reloaded when its file changes
    // (Phase 19, Step 5): it holds unsaved edits, and the reload would replace
    // them. The MaterialEditor warns about the outside change instead.
    void SetMaterialHold(std::function<bool(const AssetID&)> hold) { m_materialHold = std::move(hold); }

private:
    static void OnUpdated(const void* data, void* user);
    static void OnAdded(const void* data, void* user);
    void MarkStale(const AssetID& id, AssetType type) const;

    EventBus*              m_bus       = nullptr;
    MeshRegistry*          m_meshes    = nullptr;
    TextureRegistry*       m_textures  = nullptr;
    MaterialRegistry*      m_materials = nullptr;
    SkeletonRegistry*      m_skeletons = nullptr;
    AnimationClipRegistry* m_clips     = nullptr;
    EnvironmentRegistry*   m_environments = nullptr;
    std::function<bool(const AssetID&)> m_materialHold;
};