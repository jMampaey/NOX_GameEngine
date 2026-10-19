#include "material_registry.hpp"
#include "nox_mat.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

// ── MaterialDataPool ───────────────────────────────────────────────────────

uint32_t MaterialDataPool::Add(const MaterialData& data) {
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        if (m_used[slot]) continue;
        m_used[slot] = 1;
        m_data[slot] = data;
        return slot;
    }
    return kInvalid;
}

void MaterialDataPool::Remove(const uint32_t slot) {
    if (slot >= kSlots) return;
    m_used[slot] = 0;
    m_data[slot] = {};
}

const MaterialData* MaterialDataPool::Get(const uint32_t slot) const {
    return slot < kSlots && m_used[slot] != 0 ? &m_data[slot] : nullptr;
}

bool MaterialDataPool::Set(const uint32_t slot, const MaterialData& data) {
    if (slot >= kSlots || m_used[slot] == 0) return false;
    m_data[slot] = data;
    return true;
}

void MaterialDataPool::NoteTexture(const AssetID& texture) {
    if (texture.IsValid() && std::find(m_loadedTextures.begin(), m_loadedTextures.end(), texture) == m_loadedTextures.end())
        m_loadedTextures.push_back(texture);
}

void MaterialDataPool::NoteTextures(const MaterialData& data) {
    AssetID textures[MATERIAL_TEXTURE_SLOTS];
    MaterialTextures(data, textures);
    for (const AssetID& texture : textures) NoteTexture(texture);
}

std::vector<AssetID> MaterialDataPool::TakeLoadedTextures() {
    std::vector<AssetID> textures;
    textures.swap(m_loadedTextures);
    return textures;
}

// ── Loading ────────────────────────────────────────────────────────────────

MaterialTraits::Handle MaterialTraits::Load(const AssetID& id, const char* cookedRoot,
                                                      MaterialDataPool* pool) {
    char path[1024];
    if (!pool || !MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Material)) return kInvalid;

    FILE* file = nullptr;
    if (fopen_s(&file, path, "rb") != 0 || !file) return kInvalid; // not cooked (yet): the registry logs it

    // The whole file, at most one byte more than the largest version: the
    // version in the header decides how big it must be
    unsigned char bytes[sizeof(NoxMatFile) + 1] = {};
    const size_t  size = fread(bytes, 1, sizeof(bytes), file);
    fclose(file);

    const std::string name = DescribeKey(id);
    uint32_t          magic = 0, version = 0;
    if (size >= 8) {
        std::memcpy(&magic, bytes, 4);
        std::memcpy(&version, bytes + 4, 4);
    }
    if (size < 8 || magic != NOX_MAT_MAGIC) {
        Log::Error("[{}] '{}': not a cooked material (bad magic)", kName, path);
        return kInvalid;
    }

    MaterialData data;
    AssetID      storedId;
    if (version == NOX_MAT_VERSION) {
        if (size != sizeof(NoxMatFile)) {
            Log::Error("[{}] '{}': expected exactly {} bytes for version {}", kName, path, sizeof(NoxMatFile), version);
            return kInvalid;
        }
        NoxMatFile cooked{};
        std::memcpy(&cooked, bytes, sizeof(cooked));
        storedId = cooked.id;
        data     = MaterialFromCooked(cooked);
    } else if (version == 1) {
        if (size != sizeof(NoxMatFileV1)) {
            Log::Error("[{}] '{}': expected exactly {} bytes for version 1", kName, path, sizeof(NoxMatFileV1));
            return kInvalid;
        }
        NoxMatFileV1 cooked{};
        std::memcpy(&cooked, bytes, sizeof(cooked));
        storedId     = cooked.id;
        data.texture = cooked.texture; // the base colour; everything else the default
        data.tint    = cooked.tint;
    } else {
        Log::Error("[{}] '{}': version {} (expected {}) - recook it", kName, path, version, NOX_MAT_VERSION);
        return kInvalid;
    }

    if (storedId != id) {
        // A stray or mis-copied cooked file — never load it as the wrong asset
        Log::Error("[{}] '{}': header says {}, expected {}", kName, path, DescribeKey(storedId), name);
        return kInvalid;
    }
    const char* badField = nullptr;
    if (!IsValidMaterial(data, &badField)) {
        // The cooker never writes these; a damaged file would light wrongly
        Log::Error("[{}] '{}': {} is out of range - recook it", kName, path, badField);
        return kInvalid;
    }

    const uint32_t slot = pool->Add(data);
    if (slot == kInvalid) {
        Log::Error("[{}] data pool full - cannot load '{}'", kName, name);
        return kInvalid;
    }
    pool->NoteTextures(data);
    return slot;
}

// ── MaterialRegistry ──────────────────────────────────────────────────

void MaterialRegistry::FlushPending(TextureRegistry* textures) {
    m_registry.FlushPending(&m_pool);
    for (const AssetID& texture : m_pool.TakeLoadedTextures())
        if (textures) textures->Request(texture);
}

bool MaterialRegistry::Load(const AssetID& id) {
    return m_registry.Load(id, &m_pool) != MaterialTraits::kInvalid;
}

const MaterialData* MaterialRegistry::Get(const AssetID& id) const {
    const uint32_t slot = m_registry.Get(id);
    return slot == MaterialTraits::kInvalid ? nullptr : m_pool.Get(slot);
}

bool MaterialRegistry::Set(const AssetID& id, const MaterialData& data) {
    const uint32_t slot = m_registry.Get(id);
    if (slot == MaterialTraits::kInvalid || !m_pool.Set(slot, data)) return false;
    m_pool.NoteTextures(data); // FlushPending requests them, like a freshly loaded material's
    return true;
}

Material MaterialRegistry::Resolve(const AssetID& id, const TextureRegistry* textures) const {
    Material material; // white fallback: every texture INVALID_TEXTURE, default factors
    const MaterialData* data = Get(id);
    if (!data) return material;

    material.tint              = data->tint;
    material.metallic          = data->metallic;
    material.roughness         = data->roughness;
    material.normalStrength    = data->normalStrength;
    material.occlusionStrength = data->occlusionStrength;
    material.emissive          = data->emissive;
    material.emissiveIntensity = data->emissiveIntensity;
    material.alphaMode         = data->alphaMode;
    material.alphaCutoff       = data->alphaCutoff;

    // Looked up every time — a texture hot reload issues a new handle. An
    // empty slot, or a texture not loaded yet, stays INVALID_TEXTURE: the
    // renderer binds that slot's neutral default
    auto handle = [textures](const AssetID& texture) {
        return textures && texture.IsValid() ? textures->Get(texture) : INVALID_TEXTURE;
    };
    material.texture                  = handle(data->texture);
    material.metallicRoughnessTexture = handle(data->metallicRoughnessTexture);
    material.normalTexture            = handle(data->normalTexture);
    material.occlusionTexture         = handle(data->occlusionTexture);
    material.emissiveTexture          = handle(data->emissiveTexture);
    return material;
}
