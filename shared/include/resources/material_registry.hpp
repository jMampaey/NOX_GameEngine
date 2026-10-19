#pragma once

#include "nox_mat.hpp"
#include "resource_registry.hpp"
#include "texture_registry.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

/// @file
/// MaterialRegistry: the runtime cache of material assets.

/// Maximum number of materials in a MaterialRegistry.
constexpr uint32_t MATERIAL_REGISTRY_CAPACITY = 256;

// MaterialData (what a material is) lives in nox_mat.hpp, next to the file
// formats it is read from and written to.

/// Number of texture slots a material has (base colour, metallic-roughness,
/// normal, occlusion, emissive).
constexpr uint32_t MATERIAL_TEXTURE_SLOTS = 5;

/// A material's texture slots in a fixed order, for code that treats them alike.
/// @param data Material.
/// @param[out] out Receives base colour, metallic-roughness, normal, occlusion, emissive.
inline void MaterialTextures(const MaterialData& data, AssetID (&out)[MATERIAL_TEXTURE_SLOTS]) {
    out[0] = data.texture;
    out[1] = data.metallicRoughnessTexture;
    out[2] = data.normalTexture;
    out[3] = data.occlusionTexture;
    out[4] = data.emissiveTexture;
}

/// Fixed storage that MaterialRegistry's loads write into.
///
/// One slot more than the registry's capacity: a hot reload loads the new
/// version before it frees the old one, so for a moment both exist.
///
/// The slots are allocated once, on the heap, when the pool is constructed:
/// with the PBR fields they are about 31 KB, and a registry often lives on the
/// stack (EngineHost in a host's main, tests).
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
    /// @param texture Texture used by a material that was just loaded; invalid IDs are ignored.
    void NoteTexture(const AssetID& texture);

    /// Records every texture slot of a material (NoteTexture() for each).
    /// @param data Material that was just loaded or edited.
    void NoteTextures(const MaterialData& data);

private:
    // Sized once, never resized: pointers from Get() stay valid until the slot changes
    std::vector<MaterialData> m_data = std::vector<MaterialData>(kSlots);
    std::vector<uint8_t>      m_used = std::vector<uint8_t>(kSlots, 0);
    std::vector<AssetID>      m_loadedTextures;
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
    /// The file must be exactly one NoxMatFile (version 2) or one NoxMatFileV1
    /// (version 1, read the way a version 1 .noxmat is: texture and tint as
    /// the base colour, the rest default), with the right magic and ID, and
    /// valid field values; anything else is logged and refused.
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
/// A material refers to its textures by AssetID, and they are looked up on
/// every Resolve(), because a texture hot reload issues a new handle.
/// FlushPending() requests every texture of the materials it loaded, so
/// asking for a material is enough to get its textures too.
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
    /// the newly loaded ones use, every slot (empty slots are skipped).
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
    /// Every entity using the material changes at once. Its textures are
    /// requested at the next FlushPending(). Nothing is written to disk;
    /// saving is the MaterialEditor's job. A scheduled reload (MarkStale())
    /// would replace the edit, which is why the editor refuses to edit while
    /// IsPending().
    /// @param id   The material asset.
    /// @param data New data.
    /// @return False if the material isn't loaded.
    bool Set(const AssetID& id, const MaterialData& data);

    /// Returns whether a (re)load is scheduled and hasn't run yet.
    /// @param id The material asset.
    /// @return True if FlushPending() will (re)load it.
    [[nodiscard]] bool IsPending(const AssetID& id) const { return m_registry.IsPending(id); }

    /// Returns what the renderer needs: every texture slot's current handle
    /// and every factor.
    /// @param id       The material asset.
    /// @param textures Registry to look the texture handles up in.
    /// @return The material. An invalid, unknown or unloaded material is the
    ///         default Material (white, half-rough dielectric); an empty or
    ///         unloaded texture resolves to INVALID_TEXTURE (the renderer
    ///         binds that slot's neutral default).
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
    MaterialDataPool                          m_pool;
    ResourceRegistry<AssetID, MaterialTraits> m_registry;
};
