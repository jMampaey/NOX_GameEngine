#include "material_registry.hpp"

#include <cstring>
#include <cstdio>

// ── Private helpers ────────────────────────────────────────────────────────

uint32_t MaterialRegistry::Find(const MaterialHandle handle) const {
    if (handle == INVALID_MATERIAL) return MATERIAL_REGISTRY_CAPACITY;

    for (uint32_t i = 0; i < MATERIAL_REGISTRY_CAPACITY; ++i) {
        if (m_slots[i].occupied && m_slots[i].handle == handle) return i;
    }
    return MATERIAL_REGISTRY_CAPACITY; // not found
}

// ── Public API ─────────────────────────────────────────────────────────────

MaterialHandle MaterialRegistry::Create(const char* name, const AssetID texture, const uint32_t tint) {
    if (m_count >= MATERIAL_REGISTRY_CAPACITY) {
        fprintf(stderr, "[MaterialRegistry] capacity exceeded — cannot create '%s'\n", name ? name : "<null>");
        return INVALID_MATERIAL;
    }

    // Find the first free slot
    uint32_t slot = MATERIAL_REGISTRY_CAPACITY;
    for (uint32_t i = 0; i < MATERIAL_REGISTRY_CAPACITY; ++i) {
        if (!m_slots[i].occupied) {
            slot = i;
            break;
        }
    }

    if (slot == MATERIAL_REGISTRY_CAPACITY) {
        // m_count said there was room: the count and the occupied flags disagree.
        fprintf(stderr, "[MaterialRegistry] no free slot despite m_count=%u — cannot create '%s'\n",
                m_count, name ? name : "<null>");
        return INVALID_MATERIAL;
    }

    const MaterialHandle handle = m_nextHandle++;

    auto& [currentHandle, asset, occupied] = m_slots[slot];
    currentHandle = handle;
    asset.texture = texture;
    asset.tint = tint;
    occupied = true;

    if (name) strncpy_s(asset.name, sizeof(asset.name), name, sizeof(asset.name) - 1);
    else strncpy_s(asset.name, sizeof(asset.name), "unnamed", sizeof(asset.name) - 1);

    ++m_count;
    printf("[MaterialRegistry] created '%s' (handle=%u)\n", asset.name, handle);
    return handle;
}

void MaterialRegistry::Destroy(const MaterialHandle handle) {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return; // not found or INVALID — no-op

    printf("[MaterialRegistry] destroyed '%s' (handle=%u)\n", m_slots[idx].asset.name, handle);
    m_slots[idx] = {};
    --m_count;
}

Material MaterialRegistry::Resolve(const MaterialHandle handle, const TextureRegistry* textures) const {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return {};
    // white fallback (INVALID_TEXTURE, tint=0xFFFFFFFF from Material defaults)

    const MaterialAsset& asset = m_slots[idx].asset;
    Material mat;
    mat.tint = asset.tint;
    // Looked up every time: a hot reload gives the texture a new handle, and
    // an unregistered or not-yet-loaded texture resolves to INVALID_TEXTURE
    if (textures && asset.texture.IsValid()) mat.texture = textures->Get(asset.texture);
    return mat;
}

void MaterialRegistry::SetTexture(const MaterialHandle handle, const AssetID texture) {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return;
    m_slots[idx].asset.texture = texture;
}

void MaterialRegistry::SetTint(const MaterialHandle handle, const uint32_t tint) {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return;
    m_slots[idx].asset.tint = tint;
}

void MaterialRegistry::Rename(const MaterialHandle handle, const char* name) {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY || !name) return;

    strncpy_s(m_slots[idx].asset.name, sizeof(MaterialAsset::name), name, sizeof(MaterialAsset::name) - 1);
}

const MaterialAsset* MaterialRegistry::Get(const MaterialHandle handle) const {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return nullptr;
    return &m_slots[idx].asset;
}

void MaterialRegistry::Shutdown() {
    for (auto & m_slot : m_slots) m_slot = {};
    m_count = 0;
    // m_nextHandle intentionally NOT reset — handles must stay unique for the
    // lifetime of the process even across Shutdown/reinit cycles.
}
