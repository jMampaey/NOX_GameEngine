#include "mesh_registry.hpp"
#include "mesh_loader.hpp"

// All registry behaviour lives in ResourceRegistry (resource_registry.hpp).
// This file only connects it to the mesh loader.

MeshHandle MeshTraits::Load(const ResourcePath& path, IRenderer* renderer) {
    return MeshLoader::Load(path.c_str(), renderer);
}