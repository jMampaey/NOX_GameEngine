#include "texture_registry.hpp"
#include "texture_loader.hpp"

// All registry behaviour lives in ResourceRegistry (resource_registry.hpp).
// This file only connects it to the cooked-file naming and the texture loader.

TextureHandle TextureTraits::Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer) {
    char path[1024];
    if (!MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Texture)) return INVALID_TEXTURE;
    return TextureLoader::Load(path, renderer, id);
}
