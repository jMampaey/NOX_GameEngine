#pragma once

#include "resource_registry.hpp"
#include "texture_registry.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

/// @file
/// MaterialRegistry: the runtime cache of material assets.

/// Maximum number of materials in a MaterialRegistry.
constexpr uint32_t MATERIAL_REGISTRY_CAPACITY = 256;

/// What a material is at runtime: the cooked NoxMatFile without its header.
struct MaterialData {
    AssetID  texture = INVALID_ASSET; ///< Texture asset; untextured when invalid.
    uint32_t tint    = 0xFFFFFFFF;    ///< Packed RGBA tint.

    /// Compares all fields.
    /// @return True if texture and tint match.
    bool operator==(const MaterialData&) const = default;
};

/// Fixed storage that MaterialRegistry's loads write into.
///
/// One slot more than the registry's capacity: a hot reload loads the new
/// version before it frees the old one, so for a moment both exist.
class MaterialDataPool {
public:
    static constexpr uint32_t kInvalid = UINT32_MAX;                     ///< The invalid slot.
    static constexpr uint32_t kSlots   = MATERIAL_REGISTRY_CAPACITY + 1; ///< Number of slots.

    /// Stores material data in a free slot.
    /// @param data Data to store.
    /// @return The slot, or #kInvalid when full.
    uint32_t Add(const MaterialData& data);

    /// Frees a slot. No-op for a free or out-of-range slot.
    /// @param slot Slot to free.
    void     Remove(uint32_t slot);

    /// Returns the data in a slot.
    /// @param slot Slot to read.
    /// @return The data, or nullptr for a free or out-of-range slot.
    [[nodiscard]] const MaterialData* Get(uint32_t slot) const;

    /// Overwrites a used slot in place.
    /// @param slot Slot to overwrite.
    /// @param data New data.
    /// @return False for a free or out-of-range slot.
    bool Set(uint32_t slot, const MaterialData& data);

    /// Returns the textures of materials loaded since the last call, each once.
    ///
    /// MaterialRegistry::FlushPending requests these from the TextureRegistry.
    /// @return The texture IDs; the internal list is cleared.
    std::vector<AssetID> TakeLoadedTextures();

    /// Records a texture to report from the next TakeLoadedTextures().
    /// @param texture Texture used by a material that was just loaded.
    void NoteTexture(const AssetID& texture);

private:
    MaterialData         m_data[kSlots] = {};
    bool                 m_used[kSlots] = {};
    std::vector<AssetID> m_loadedTextures;
};

/// ResourceRegistry traits for materials. The "handle" is a MaterialDataPool slot.
struct MaterialTraits {
    using Handle  = uint32_t;         ///< A MaterialDataPool slot.
    using Context = MaterialDataPool; ///< Where loaded materials are stored.

    static constexpr Handle      kInvalid  = MaterialDataPool::kInvalid;  ///< The invalid slot.
    static constexpr uint32_t    kCapacity = MATERIAL_REGISTRY_CAPACITY;  ///< Maximum number of materials.
    static constexpr const char* kName     = "MaterialRegistry";          ///< Log prefix.

    /// Reads `<cookedRoot>/<uuid>.noxmtl` into the pool.
    ///
    /// The file must be exactly one NoxMatFile with the right magic, version
    /// and ID; anything else is logged and refused.
    /// @param id         The material asset.
    /// @param cookedRoot Folder holding the cooked assets.
    /// @param pool       Pool to store the data in.
    /// @return The slot, or MaterialDataPool::kInvalid on failure.
    static Handle Load(const AssetID& id, const char* cookedRoot, MaterialDataPool* pool);

    /// Frees a material's slot.
    /// @param slot Slot to free.
    /// @param pool Pool that owns it.
    static void   Destroy(const Handle slot, MaterialDataPool* pool) { pool->Remove(slot); }
};

/// Runtime cache of material assets (.noxmat source, cooked to .noxmtl), keyed by AssetID.
///
/// Same contract as MeshRegistry and TextureRegistry: Request() now, load at
/// FlushPending(), MarkStale() to hot-reload, and a failed load stays
/// registered and is retried when marked stale. It's built on the same
/// ResourceRegistry template; the "handle" is a slot in a small data pool
/// (MaterialDataPool) instead of a GPU handle, because a material is just data.
///
/// A material refers to its texture by AssetID, and that texture is looked up
/// on every Resolve(), because a texture hot reload issues a new handle.
/// FlushPending() requests the textures of the materials it loaded, so asking
/// for a material is enough to get its texture too.
///
/// Entities refer to materials by AssetID (the `material` field of nox.Material).
/// Main thread only, like the other registries.
///
/// @code
/// materials.Init(cookedDir);
/// materials.Request(id);                               // e.g. SceneAssets::EnsureLoaded
/// materials.FlushPending(&textures);                   // top of the frame, before textures.FlushPending
/// const Material m = materials.Resolve(id, &textures); // white fallback until loaded
/// @endcode
class MaterialRegistry {
public:
    MaterialRegistry() = default;
    MaterialRegistry(const MaterialRegistry&)            = delete;
    MaterialRegistry& operator=(const MaterialRegistry&) = delete;

    /// Sets the cooked-asset folder. Call before the first load.
    /// @param cookedRoot Folder holding the cooked assets.
    void Init(const char* cookedRoot) { m_registry.Init(cookedRoot); }

    /// Registers a material to load at the next FlushPending(); see ResourceRegistry::Request.
    /// @param id The material asset.
    void Request(const AssetID& id) { m_registry.Request(id); }

    /// Schedules a reload at the next FlushPending(); see ResourceRegistry::MarkStale.
    /// @param id The material asset.
    void MarkStale(const AssetID& id) { m_registry.MarkStale(id); }

    /// (Re)loads every requested or stale material, then requests the textures
    /// the newly loaded ones use (null textures are skipped).
    ///
    /// Call before TextureRegistry's FlushPending so those textures load in the same frame.
    /// @param textures Registry to request the textures from.
    void FlushPending(TextureRegistry* textures);

    /// Loads a material now, for tests and tools. The editor uses Request() + FlushPending().
    /// @param id The material asset.
    /// @return False if the cooked file is missing or invalid; the ID stays registered.
    bool Load(const AssetID& id);

    /// Returns a loaded material's data.
    /// @param id The material asset.
    /// @return The data, or nullptr when unknown, not loaded yet, or failed.
    [[nodiscard]] const MaterialData* Get(const AssetID& id) const;

    /// Overwrites a loaded material's data in place, for the editor's live edits.
    ///
    /// Every entity using the material changes at once. The new texture is
    /// requested at the next FlushPending(). Nothing is written to disk; saving
    /// is the MaterialEditor's job. A scheduled reload (MarkStale()) would
    /// replace the edit, which is why the editor refuses to edit while
    /// IsPending().
    /// @param id   The material asset.
    /// @param data New data.
    /// @return False if the material isn't loaded.
    bool Set(const AssetID& id, const MaterialData& data);

    /// Returns whether a (re)load is scheduled and hasn't run yet.
    /// @param id The material asset.
    /// @return True if FlushPending() will (re)load it.
    [[nodiscard]] bool IsPending(const AssetID& id) const { return m_registry.IsPending(id); }

    /// Returns what the renderer needs: the texture's current handle and the tint.
    /// @param id       The material asset.
    /// @param textures Registry to look the texture handle up in.
    /// @return The material. An invalid, unknown or unloaded material is the
    ///         white fallback; an unloaded texture resolves to INVALID_TEXTURE
    ///         (the renderer's white texture).
    [[nodiscard]] Material Resolve(const AssetID& id, const TextureRegistry* textures) const;

    /// Unloads one material and forgets it.
    /// @param id The material asset.
    void Unload(const AssetID& id) { m_registry.Unload(id, &m_pool); }

    /// Unloads every material.
    void Shutdown() { m_registry.Shutdown(&m_pool); }

    /// Visits every loaded material.
    /// @tparam Fn Callable as `fn(const AssetID&, const MaterialData&)`.
    /// @param fn  Called once per loaded material.
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        m_registry.ForEach([&](const AssetID& id, const uint32_t slot) {
            if (const MaterialData* data = m_pool.Get(slot)) fn(id, *data);
        });
    }

    /// @return Number of registered materials, including failed loads.
    [[nodiscard]] uint32_t Count() const { return m_registry.Count(); }

private:
    MaterialDataPool                                m_pool;
    ResourceRegistry<AssetID, MaterialTraits> m_registry;
};