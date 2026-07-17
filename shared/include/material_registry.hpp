#pragma once

#include "types.hpp"

// ── MaterialRegistry ───────────────────────────────────────────────────────
//
// Stores named, reusable MaterialAsset entries that any number of entities
// can reference by MaterialHandle. Mutating an asset is immediately visible
// to every entity that holds its handle
//
// This is intentionally NOT an asset cache (no file paths, no GPU handles,
// no hot-reload). It is a runtime table of material definitions owned by
// the editor / game layer.
//
// Thread safety: all methods mus be called from the main thread only.auto
//
// Usage:
//   // Create a shared material
//   MaterialHandle stone = registry.Create("stone_wall", {texHandle, 0xFFFFFFFF});
//
//   // Assign to entities (via IScene::SetMaterial) using the same handle
//   // — both entities see any future mutation automatically.
//
//   // Mutate the asset (e.g. swap texture after a hot-reload)
//   registry.SetMaterial(stone, {newTexHandle, 0xFFFFFFFF});
//
//   // Resolve at draw time
//   Material mat = registry.Resolve(handle);   // returns white fallback for INVALID_MATERIAL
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
    // Duplicate names are allows - the handle is the unique identity
    // Returns INVALID_MATERIAL if the registry is full.
    MaterialHandle Create(const char* name, Material mat = {});

    // Remove an entry. Entities still holding this handle will receive the
    // white fallback material from Resolve() next frame. No-op for
    // INVALID_MATERIAL or any already-destroyed handle.
    void Destroy(MaterialHandle handle);

    // Resolve a handle to its Material for passing to DrawMesh.
    // Returns the white 1x1 fallback (INVALID_TEXTURE, 0xFFFFFF) for
    // INVALID_MATERIAL or any handle that has been destroyed.
    Material Resolve(MaterialHandle handle) const;

    // Replace the Material stored in an existing entry.
    // All entities using this handle will reflect the change next frame.
    // No-op for INVALID_MATERIAL or unknown handles.
    void SetMaterial(MaterialHandle handle, Material mat);

    // Update the display name of and existing entry.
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
