#include "asset_reloader.hpp"
#include "asset_events.hpp"

void AssetReloader::Init(EventBus* bus, MeshRegistry* meshes, TextureRegistry* textures,
                         MaterialRegistry* materials) {
    Shutdown();
    if (!bus) return;

    m_bus       = bus;
    m_meshes    = meshes;
    m_textures  = textures;
    m_materials = materials;
    m_bus->Subscribe(EVENT_ASSET_UPDATED, OnUpdated, this);
    m_bus->Subscribe(EVENT_ASSET_ADDED,   OnAdded,   this);
}

void AssetReloader::Shutdown() {
    if (!m_bus) return;
    m_bus->Unsubscribe(EVENT_ASSET_UPDATED, OnUpdated);
    m_bus->Unsubscribe(EVENT_ASSET_ADDED,   OnAdded);
    m_bus = nullptr;
}

void AssetReloader::OnUpdated(const void* data, void* user) {
    const auto* event = static_cast<const AssetUpdatedEvent*>(data);
    static_cast<const AssetReloader*>(user)->MarkStale(event->id, event->type);
}

void AssetReloader::OnAdded(const void* data, void* user) {
    const auto* event = static_cast<const AssetAddedEvent*>(data);
    static_cast<const AssetReloader*>(user)->MarkStale(event->id, event->type);
}

void AssetReloader::MarkStale(const AssetID& id, const AssetType type) const {
    switch (type) {
        case AssetType::Mesh:
            if (m_meshes) m_meshes->MarkStale(id);
            break;
        case AssetType::Texture:
            if (m_textures) m_textures->MarkStale(id);
            break;
        case AssetType::Material:
            // its texture is requested when it reloads; one with unsaved edits is kept as it is
            if (m_materials && !(m_materialHold && m_materialHold(id))) m_materials->MarkStale(id);
            break;
        case AssetType::Model:
            // Nothing is loaded for the model itself; its meshes have their own events
            break;
        case AssetType::Skeleton:
            // A failed reload keeps the previous version (CpuAssetRegistry)
            if (m_skeletons) m_skeletons->MarkStale(id);
            break;
        case AssetType::AnimationClip:
            if (m_clips) m_clips->MarkStale(id);
            break;
        case AssetType::Environment:
            // A re-cooked .hdr: the new map replaces the old one (HDR environment maps, step 3)
            if (m_environments) m_environments->MarkStale(id);
            break;
    }
}