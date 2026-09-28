#include "mesh_registry.hpp"
#include "mesh_loader.hpp"

// All registry behaviour lives in ResourceRegistry (resource_registry.hpp).
// This file only connects it to the cooked-file naming and the mesh loader.

MeshHandle MeshTraits::Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer) {
    char path[1024];
    if (!MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Mesh)) return INVALID_MESH;
    return MeshLoader::Load(path, renderer, id);
}
