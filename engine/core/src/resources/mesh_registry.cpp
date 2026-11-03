#include "mesh_registry.hpp"
#include "material_registry.hpp"
#include "mesh_loader.hpp"

#include <algorithm>

// The generic registry behaviour lives in ResourceRegistry
// (resource_registry.hpp). This file connects it to the cooked-file naming
// and the mesh loader, and keeps the submesh tables in step with the handles:
// MeshTraits::Load stores a table for every new handle and Destroy drops it,
// and since a hot reload loads the new handle before it destroys the old one,
// the old table lives exactly as long as the old handle.

MeshHandle MeshTraits::Load(const AssetID& id, const char* cookedRoot, MeshLoadContext* ctx) {
    char path[1024];
    if (!MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Mesh)) return INVALID_MESH;

    std::vector<NoxSubmesh> submeshes;
    const MeshHandle        handle = MeshLoader::Load(path, ctx->renderer, id, &submeshes);
    if (handle != INVALID_MESH && ctx->owner) {
        ctx->owner->m_submeshes[handle] = std::move(submeshes);
        ctx->owner->m_justLoaded.push_back(handle);
    }
    return handle;
}

void MeshTraits::Destroy(const Handle handle, MeshLoadContext* ctx) {
    ctx->renderer->DestroyMesh(handle);
    if (ctx->owner) {
        ctx->owner->m_submeshes.erase(handle);
        std::erase(ctx->owner->m_justLoaded, handle);
    }
}

MeshHandle MeshRegistry::Load(const AssetID& id, IRenderer* renderer) {
    if (!renderer) return INVALID_MESH;
    MeshLoadContext ctx{renderer, this};
    return m_registry.Load(id, &ctx);
}

void MeshRegistry::FlushPending(IRenderer* renderer, MaterialRegistry* materials) {
    if (!renderer) return;
    MeshLoadContext ctx{renderer, this};
    m_registry.FlushPending(&ctx);

    // Default materials of what loaded since last time (here or in Load)
    if (materials) {
        for (const MeshHandle handle : m_justLoaded) {
            const auto table = m_submeshes.find(handle);
            if (table == m_submeshes.end()) continue;
            for (const NoxSubmesh& submesh : table->second)
                if (submesh.defaultMaterial.IsValid()) materials->Request(submesh.defaultMaterial);
        }
    }
    m_justLoaded.clear();
}

void MeshRegistry::Unload(const AssetID& id, IRenderer* renderer) {
    if (!renderer) return;
    MeshLoadContext ctx{renderer, this};
    m_registry.Unload(id, &ctx);
}

void MeshRegistry::Shutdown(IRenderer* renderer) {
    if (!renderer) return;
    MeshLoadContext ctx{renderer, this};
    m_registry.Shutdown(&ctx);
    m_submeshes.clear();
    m_justLoaded.clear();
}

const NoxSubmesh* MeshRegistry::GetSubmeshes(const AssetID& id, uint32_t* outCount) const {
    if (outCount) *outCount = 0;
    const MeshHandle handle = m_registry.Get(id);
    if (handle == INVALID_MESH) return nullptr;
    const auto table = m_submeshes.find(handle);
    if (table == m_submeshes.end() || table->second.empty()) return nullptr;
    if (outCount) *outCount = static_cast<uint32_t>(table->second.size());
    return table->second.data();
}