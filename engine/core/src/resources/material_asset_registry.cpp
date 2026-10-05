#include "material_asset_registry.hpp"
#include "nox_mat.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstdio>

// ── MaterialDataPool ───────────────────────────────────────────────────────

uint32_t MaterialDataPool::Add(const MaterialData& data) {
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        if (m_used[slot]) continue;
        m_used[slot] = true;
        m_data[slot] = data;
        return slot;
    }
    return kInvalid;
}

void MaterialDataPool::Remove(const uint32_t slot) {
    if (slot >= kSlots) return;
    m_used[slot] = false;
    m_data[slot] = {};
}

const MaterialData* MaterialDataPool::Get(const uint32_t slot) const {
    return slot < kSlots && m_used[slot] ? &m_data[slot] : nullptr;
}

void MaterialDataPool::NoteTexture(const AssetID& texture) {
    if (texture.IsValid() && std::find(m_loadedTextures.begin(), m_loadedTextures.end(), texture) == m_loadedTextures.end())
        m_loadedTextures.push_back(texture);
}

std::vector<AssetID> MaterialDataPool::TakeLoadedTextures() {
    std::vector<AssetID> textures;
    textures.swap(m_loadedTextures);
    return textures;
}

// ── Loading ────────────────────────────────────────────────────────────────

MaterialAssetTraits::Handle MaterialAssetTraits::Load(const AssetID& id, const char* cookedRoot,
                                                      MaterialDataPool* pool) {
    char path[1024];
    if (!pool || !MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Material)) return kInvalid;

    FILE* file = nullptr;
    if (fopen_s(&file, path, "rb") != 0 || !file) return kInvalid; // not cooked (yet): the registry logs it

    NoxMatFile cooked{};
    const bool complete = fread(&cooked, sizeof(cooked), 1, file) == 1;
    const bool trailing = complete && fgetc(file) != EOF;
    fclose(file);

    const std::string name = DescribeKey(id);
    if (!complete || trailing) {
        Log::Error("[{}] '{}': expected exactly {} bytes", kName, path, sizeof(NoxMatFile));
        return kInvalid;
    }
    if (cooked.magic != NOX_MAT_MAGIC) {
        Log::Error("[{}] '{}': not a cooked material (bad magic)", kName, path);
        return kInvalid;
    }
    if (cooked.version != NOX_MAT_VERSION) {
        Log::Error("[{}] '{}': version {} (expected {}) - recook it", kName, path, cooked.version, NOX_MAT_VERSION);
        return kInvalid;
    }
    if (cooked.id != id) {
        // A stray or mis-copied cooked file — never load it as the wrong asset
        Log::Error("[{}] '{}': header says {}, expected {}", kName, path, DescribeKey(cooked.id), name);
        return kInvalid;
    }

    const uint32_t slot = pool->Add({cooked.texture, cooked.tint});
    if (slot == kInvalid) {
        Log::Error("[{}] data pool full - cannot load '{}'", kName, name);
        return kInvalid;
    }
    pool->NoteTexture(cooked.texture);
    return slot;
}

// ── MaterialAssetRegistry ──────────────────────────────────────────────────

void MaterialAssetRegistry::FlushPending(TextureRegistry* textures) {
    m_registry.FlushPending(&m_pool);
    for (const AssetID& texture : m_pool.TakeLoadedTextures())
        if (textures) textures->Request(texture);
}

bool MaterialAssetRegistry::Load(const AssetID& id) {
    return m_registry.Load(id, &m_pool) != MaterialAssetTraits::kInvalid;
}

const MaterialData* MaterialAssetRegistry::Get(const AssetID& id) const {
    const uint32_t slot = m_registry.Get(id);
    return slot == MaterialAssetTraits::kInvalid ? nullptr : m_pool.Get(slot);
}

Material MaterialAssetRegistry::Resolve(const AssetID& id, const TextureRegistry* textures) const {
    Material material; // white fallback: INVALID_TEXTURE, tint FFFFFFFF
    const MaterialData* data = Get(id);
    if (!data) return material;

    material.tint = data->tint;
    // Looked up every time — a texture hot reload issues a new handle
    if (textures && data->texture.IsValid()) material.texture = textures->Get(data->texture);
    return material;
}