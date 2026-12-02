#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

/// @file
/// TextureRegistry: AssetID to GPU texture handle.

/// Maximum number of textures in a TextureRegistry.
constexpr uint32_t TEXTURE_REGISTRY_CAPACITY = 256;

/// ResourceRegistry traits for textures.
struct TextureTraits {
    using Handle  = TextureHandle; ///< GPU texture handle.
    using Context = IRenderer;     ///< Uploads and destroys textures.

    static constexpr Handle      kInvalid  = INVALID_TEXTURE;           ///< The invalid handle.
    static constexpr uint32_t    kCapacity = TEXTURE_REGISTRY_CAPACITY; ///< Maximum number of textures.
    static constexpr const char* kName     = "TextureRegistry";         ///< Log prefix.

    /// Builds the cooked path and loads it through TextureLoader, which checks the header's AssetID.
    ///
    /// Defined in texture_registry.cpp.
    /// @param id         The texture asset.
    /// @param cookedRoot Folder holding the cooked assets.
    /// @param renderer   Renderer to upload to.
    /// @return The texture, or INVALID_TEXTURE on failure.
    static Handle Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer);

    /// Destroys a texture through the renderer.
    /// @param handle   Texture to destroy.
    /// @param renderer Renderer that owns it.
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyTexture(handle); }
};

/// Maps AssetIDs to GPU texture handles.
///
/// The cooked file for an ID is `<cookedRoot>/<uuid>.noxtex` (MakeCookedPath)
/// and must carry the same ID in its header, or the load is rejected. Loading,
/// failed-load retry, hot reload and the thread contract are documented on
/// ResourceRegistry.
///
/// @note A hot reload issues a new TextureHandle, and freed slots are reused.
/// Anything that stores a texture handle must look it up again. That's why
/// materials store their texture's AssetID and MaterialRegistry::Resolve looks
/// the handle up every time.
///
/// @code
/// registry.Init("assets");
/// TextureHandle brick = registry.Load(brickId, renderer);
/// registry.MarkStale(brickId);                 // on EVENT_ASSET_UPDATED
/// registry.FlushPending(renderer);             // top of the frame
/// renderer->DrawMesh(mesh, world, Material{registry.Get(brickId)});
///
/// registry.ForEach([](const AssetID& id, TextureHandle h) { ... });
/// @endcode
using TextureRegistry = ResourceRegistry<AssetID, TextureTraits>;