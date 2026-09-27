#include "texture_registry.hpp"
#include "texture_loader.hpp"

// All registry behaviour lives in ResourceRegistry (resource_registry.hpp).
// This file only connects it to the texture loader.

TextureHandle TextureTraits::Load(const ResourcePath& path, IRenderer* renderer) {
    return TextureLoader::Load(path.c_str(), renderer);
}