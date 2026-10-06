#pragma once

#include "resource_registry.hpp"
#include "texture_registry.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

// ── MaterialRegistry (Phase 19) ────────────────────────────────────────────
//
// Materials are assets (.noxmat source, cooked to .noxmtl). This is their
// runtime cache, keyed by AssetID, with the same contract as MeshRegistry and
// TextureRegistry — Request now, load at FlushPending, MarkStale to
// hot-reload, a failed load stays registered and is retried when marked
// stale. It is built on the same ResourceRegistry template; the "handle" is a
// slot in a small data pool (MaterialDataPool) instead of a GPU handle,
// because a material is just data.
//
// A material refers to its texture by AssetID and that texture is looked up
// on every Resolve (Phase 14, Decision 2: a texture hot reload issues a new
// handle). FlushPending requests the textures of the materials it loaded, so
// asking for a material is enough to get its texture too.
//
// Entities refer to materials by AssetID (nox.Material.material, Phase 19
// Step 3). Until Step 3 this was a handle-based table of named materials
// saved inside each scene; built as MaterialAssetRegistry in Step 2, it took
// this name when that table was removed.
//
// Main thread only, like the other registries.
//
// Usage:
//   materials.Init(cookedDir);
//   materials.Request(id);                    // e.g. SceneAssets::EnsureLoaded
//   materials.FlushPending(&textures);        // top of the frame, before textures.FlushPending
//   const Material m = materials.Resolve(id, &textures); // white fallback until loaded

constexpr uint32_t MATERIAL_REGISTRY_CAPACITY = 256;

// What a material is at runtime (the cooked NoxMatFile without its header)
struct MaterialData {
    AssetID  texture = INVALID_ASSET; // untextured when invalid
    uint32_t tint    = 0xFFFFFFFF;

    bool operator==(const MaterialData&) const = default;
};

// Fixed storage the registry's loads write into. One slot more than the
// registry's capacity: a hot reload loads the new version before it frees
// the old one, so for a moment both exist.
class MaterialDataPool {
public:
    static constexpr uint32_t kInvalid = UINT32_MAX;
    static constexpr uint32_t kSlots   = MATERIAL_REGISTRY_CAPACITY + 1;

    uint32_t Add(const MaterialData& data); // kInvalid when full
    void     Remove(uint32_t slot);         // no-op for a free or out-of-range slot

    [[nodiscard]] const MaterialData* Get(uint32_t slot) const;

    // Overwrites a used slot in place; false for a free or out-of-range one
    bool Set(uint32_t slot, const MaterialData& data);

    // Textures of materials loaded since the last call, each once — what
    // MaterialRegistry::FlushPending requests from the TextureRegistry
    std::vector<AssetID> TakeLoadedTextures();
    void NoteTexture(const AssetID& texture);

private:
    MaterialData         m_data[kSlots] = {};
    bool                 m_used[kSlots] = {};
    std::vector<AssetID> m_loadedTextures;
};

struct MaterialTraits {
    using Handle  = uint32_t; // a MaterialDataPool slot
    using Context = MaterialDataPool;

    static constexpr Handle      kInvalid  = MaterialDataPool::kInvalid;
    static constexpr uint32_t    kCapacity = MATERIAL_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "MaterialRegistry";

    // Reads "<cookedRoot>/<uuid>.noxmtl": exactly one NoxMatFile with the
    // right magic, version and ID — anything else is logged and refused
    static Handle Load(const AssetID& id, const char* cookedRoot, MaterialDataPool* pool);
    static void   Destroy(const Handle slot, MaterialDataPool* pool) { pool->Remove(slot); }
};

class MaterialRegistry {
public:
    MaterialRegistry() = default;
    MaterialRegistry(const MaterialRegistry&)            = delete;
    MaterialRegistry& operator=(const MaterialRegistry&) = delete;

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

    // The editor's live edits (Phase 19, Step 5): overwrites a LOADED
    // material's data in place, so every entity using it changes at once. The
    // new texture is requested at the next FlushPending. Nothing is written
    // anywhere — saving is the MaterialEditor's job. A scheduled reload
    // (MarkStale) would replace the edit, which is why the editor refuses to
    // edit while IsPending. False if the material isn't loaded.
    bool Set(const AssetID& id, const MaterialData& data);

    // A (re)load is scheduled and hasn't run yet
    [[nodiscard]] bool IsPending(const AssetID& id) const { return m_registry.IsPending(id); }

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
    ResourceRegistry<AssetID, MaterialTraits> m_registry;
};