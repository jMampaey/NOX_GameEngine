#pragma once

#include "resource_registry.hpp"
#include "texture_registry.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

// ── MaterialAssetRegistry (Phase 19, Step 2) ───────────────────────────────
//
// Materials as assets at runtime: a cache of cooked .noxmtl files keyed by
// AssetID, with the same contract as MeshRegistry and TextureRegistry —
// Request now, load at FlushPending, MarkStale to hot-reload, a failed load
// stays registered and is retried when marked stale. It is built on the same
// ResourceRegistry template; the "handle" is a slot in a small data pool
// (MaterialDataPool) instead of a GPU handle, because a material is just data.
//
// A material refers to its texture by AssetID and that texture is looked up
// on every Resolve (Phase 14, Decision 2: a texture hot reload issues a new
// handle). FlushPending requests the textures of the materials it loaded, so
// asking for a material is enough to get its texture too.
//
// This lives NEXT TO the handle-based MaterialRegistry for now: entities still
// hold MaterialHandles until Step 3 switches nox.Material to an AssetID, moves
// RenderSystem / SelectionOutline / the editor over, and deletes the old
// registry (at which point this one takes the MaterialRegistry name).
//
// Main thread only, like the other registries.
//
// Usage:
//   materials.Init(cookedDir);
//   materials.Request(id);                    // e.g. while loading a scene
//   materials.FlushPending(&textures);        // top of the frame, before textures.FlushPending
//   const Material m = materials.Resolve(id, &textures); // white fallback until loaded

constexpr uint32_t MATERIAL_ASSET_REGISTRY_CAPACITY = 256;

// What a material is at runtime (the cooked NoxMatFile without its header)
struct MaterialData {
    AssetID  texture = INVALID_ASSET; // untextured when invalid
    uint32_t tint    = 0xFFFFFFFF;
};

// Fixed storage the registry's loads write into. One slot more than the
// registry's capacity: a hot reload loads the new version before it frees
// the old one, so for a moment both exist.
class MaterialDataPool {
public:
    static constexpr uint32_t kInvalid = UINT32_MAX;
    static constexpr uint32_t kSlots   = MATERIAL_ASSET_REGISTRY_CAPACITY + 1;

    uint32_t Add(const MaterialData& data); // kInvalid when full
    void     Remove(uint32_t slot);         // no-op for a free or out-of-range slot

    [[nodiscard]] const MaterialData* Get(uint32_t slot) const;

    // Textures of materials loaded since the last call, each once — what
    // MaterialAssetRegistry::FlushPending requests from the TextureRegistry
    std::vector<AssetID> TakeLoadedTextures();
    void NoteTexture(const AssetID& texture);

private:
    MaterialData         m_data[kSlots] = {};
    bool                 m_used[kSlots] = {};
    std::vector<AssetID> m_loadedTextures;
};

struct MaterialAssetTraits {
    using Handle  = uint32_t; // a MaterialDataPool slot
    using Context = MaterialDataPool;

    static constexpr Handle      kInvalid  = MaterialDataPool::kInvalid;
    static constexpr uint32_t    kCapacity = MATERIAL_ASSET_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "MaterialAssetRegistry";

    // Reads "<cookedRoot>/<uuid>.noxmtl": exactly one NoxMatFile with the
    // right magic, version and ID — anything else is logged and refused
    static Handle Load(const AssetID& id, const char* cookedRoot, MaterialDataPool* pool);
    static void   Destroy(const Handle slot, MaterialDataPool* pool) { pool->Remove(slot); }
};

class MaterialAssetRegistry {
public:
    MaterialAssetRegistry() = default;
    MaterialAssetRegistry(const MaterialAssetRegistry&)            = delete;
    MaterialAssetRegistry& operator=(const MaterialAssetRegistry&) = delete;

    void Init(const char* cookedRoot) { m_registry.Init(cookedRoot); }

    void Request(const AssetID& id) { m_registry.Request(id); }
    void MarkStale(const AssetID& id) { m_registry.MarkStale(id); }

    // (Re)loads every requested or stale material, then requests the textures
    // the newly loaded ones use (null textures: skipped). Call before
    // TextureRegistry::FlushPending so those textures load in the same frame.
    void FlushPending(TextureRegistry* textures);

    // Loads now (for tests and tools; the editor uses Request + FlushPending).
    // False if the cooked file is missing or invalid — the ID stays registered.
    bool Load(const AssetID& id);

    // The loaded material, or nullptr when unknown, not loaded yet or failed
    [[nodiscard]] const MaterialData* Get(const AssetID& id) const;

    // What the renderer needs: the texture's current handle and the tint. An
    // invalid, unknown or unloaded material is the white fallback; an unloaded
    // texture resolves to INVALID_TEXTURE (the renderer's white texture).
    [[nodiscard]] Material Resolve(const AssetID& id, const TextureRegistry* textures) const;

    void Unload(const AssetID& id) { m_registry.Unload(id, &m_pool); }
    void Shutdown() { m_registry.Shutdown(&m_pool); }

    // Visits every loaded material as fn(const AssetID&, const MaterialData&)
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        m_registry.ForEach([&](const AssetID& id, const uint32_t slot) {
            if (const MaterialData* data = m_pool.Get(slot)) fn(id, *data);
        });
    }

    [[nodiscard]] uint32_t Count() const { return m_registry.Count(); } // registered, incl. failed loads

private:
    MaterialDataPool                                m_pool;
    ResourceRegistry<AssetID, MaterialAssetTraits> m_registry;
};