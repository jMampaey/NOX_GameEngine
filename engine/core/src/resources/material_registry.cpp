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

MaterialHandle MaterialRegistry::Create(const char* name, const Material mat) {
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

    const MaterialHandle handle = m_nextHandle++;

    auto& [currentHandle, asset, occupied] = m_slots[slot];
    currentHandle = handle;
    asset.mat = mat;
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

Material MaterialRegistry::Resolve(const MaterialHandle handle) const {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return {};
    // white fallback (INVALID_TEXTURE, tint=0xFFFFFFFF from Material defaults)

    return m_slots[idx].asset.mat;
}


void MaterialRegistry::SetMaterial(const MaterialHandle handle, const Material mat) {
    const uint32_t idx = Find(handle);
    if (idx >= MATERIAL_REGISTRY_CAPACITY) return;

    m_slots[idx].asset.mat = mat;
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
