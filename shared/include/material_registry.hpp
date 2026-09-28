#pragma once

#include "types.hpp"
#include "texture_registry.hpp"

// ── MaterialRegistry ───────────────────────────────────────────────────────
//
// Stores named, reusable MaterialAsset entries that any number of entities
// can reference by MaterialHandle. Mutating an asset is immediately visible
// to every entity that holds its handle.
//
// A material refers to its texture by AssetID (Phase 14, Decision 2), and the
// TextureHandle is looked up every time the material is resolved. A texture
// hot reload issues a new handle and the renderer reuses freed slots, so a
// stored handle could silently start naming a different texture; a stored
// AssetID can't.
//
// This is intentionally NOT an asset cache (no file paths, no GPU handles,
// no hot-reload). It is a runtime table of material definitions owned by
// the editor / game layer.
//
// Thread safety: all methods must be called from the main thread only.
//
// Usage:
//   // Create a shared material
//   MaterialHandle stone = registry.Create("stone_wall", stoneTextureId);
//
//   // Assign to entities (via IScene::SetMaterial) using the same handle
//   // — both entities see any future mutation automatically.
//   registry.SetTint(stone, Math::PackRGBA(0.8f, 0.8f, 0.8f, 1.f));
//
//   // Resolve at draw time — looks the texture up in the texture registry
//   Material mat = registry.Resolve(handle, &textureRegistry);
//   renderer->DrawMesh(mesh, world, mat);
//
//   // Iterate (inspector material picker)
//   registry.ForEach([](MaterialHandle h, const MaterialAsset& a) { ... });

constexpr uint32_t MATERIAL_REGISTRY_CAPACITY = 128;

class MaterialRegistry {
public:
    MaterialRegistry() = default;
    ~MaterialRegistry() = default;

    // Non-copyable
    MaterialRegistry(const MaterialRegistry&) = delete;
    MaterialRegistry& operator=(const MaterialRegistry&) = delete;

    // Create a new named material and return its handle.
    // Duplicate names are allowed — the handle is the unique identity.
    // texture may be INVALID_ASSET (untextured) and doesn't have to be loaded.
    // Returns INVALID_MATERIAL if the registry is full.
    MaterialHandle Create(const char* name, AssetID texture = INVALID_ASSET, uint32_t tint = 0xFFFFFFFF);

    // Remove an entry. Entities still holding this handle will receive the
    // white fallback material from Resolve() next frame. No-op for
    // INVALID_MATERIAL or any already-destroyed handle.
    void Destroy(MaterialHandle handle);

    // Resolve a handle to the Material DrawMesh needs: the texture's CURRENT
    // handle from `textures`, plus the base tint.
    //   - INVALID_MATERIAL / destroyed handle → white fallback
    //     (INVALID_TEXTURE, 0xFFFFFFFF)
    //   - untextured material, null registry, or a texture that isn't loaded
    //     (yet) → INVALID_TEXTURE with the material's tint
    Material Resolve(MaterialHandle handle, const TextureRegistry* textures) const;

    // Change the texture asset / base tint of an existing entry. All entities
    // using this handle reflect the change next frame. No-op for
    // INVALID_MATERIAL or unknown handles.
    void SetTexture(MaterialHandle handle, AssetID texture);
    void SetTint(MaterialHandle handle, uint32_t tint);

    // Update the display name of an existing entry.
    // No-op for INVALID_MATERIAL or unknown handles.
    void Rename(MaterialHandle handle, const char* name);

    // Returns a const pointer to the asset for a handle, or nullptr if the
    // handle is invalid / destroyed. Pointer is valid until the next call
    // to Create() or Destroy()
    [[nodiscard]] const MaterialAsset* Get(MaterialHandle handle) const;

    // Returns the number of live entries
    [[nodiscard]] uint32_t Count() const { return m_count; }

    // Iterate all live entries.  Callback receives (handle, asset) for each.
    // Do not call Create / Destroy inside the callback.
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        for (const auto& [handle, asset, occupied]: m_slots) { if (occupied) fn(handle, asset); }
    }

    // Destroy all entries and reset to empty.
    void Shutdown();

private:
    // Find a slot index by handle.  Returns MATERIAL_REGISTRY_CAPACITY if
    // the handle is INVALID_MATERIAL or not found.
    [[nodiscard]] uint32_t Find(MaterialHandle handle) const;

    struct Slot {
        MaterialHandle handle = INVALID_MATERIAL;
        MaterialAsset asset = {};
        bool occupied = false;
    };

    Slot m_slots[MATERIAL_REGISTRY_CAPACITY] = {};
    uint32_t m_count = 0;
    uint32_t m_nextHandle = 0; // monotonically increasing; never reused
};
