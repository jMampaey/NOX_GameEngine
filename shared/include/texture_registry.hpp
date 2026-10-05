#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

// ── TextureRegistry ────────────────────────────────────────────────────────
//
// Maps AssetIDs to GPU texture handles. The cooked file for an ID is
// "<cookedRoot>/<uuid>.noxtex" (MakeCookedPath) and must carry the same ID in
// its header, or the load is rejected. The behaviour (loading, failed-load
// retry, hot reload, thread contract) is documented on ResourceRegistry in
// resource_registry.hpp.
//
// Note: a hot reload issues a NEW TextureHandle, and freed slots are reused.
// Anything that stores a texture handle must look it up again — which is why
// materials store their texture's AssetID and MaterialRegistry::Resolve looks
// the handle up every time.
//
// Usage:
//   registry.Init("assets");
//   TextureHandle brick = registry.Load(brickId, renderer);
//   registry.MarkStale(brickId);                 // EVENT_ASSET_UPDATED
//   registry.FlushPending(renderer);             // top of the frame
//   renderer->DrawMesh(mesh, world, Material{registry.Get(brickId)});
//
//   registry.ForEach([](const AssetID& id, TextureHandle h) { ... });

constexpr uint32_t TEXTURE_REGISTRY_CAPACITY = 256;

struct TextureTraits {
    using Handle  = TextureHandle;
    using Context = IRenderer;

    static constexpr Handle      kInvalid  = INVALID_TEXTURE;
    static constexpr uint32_t    kCapacity = TEXTURE_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "TextureRegistry";

    // Builds the cooked path and loads it through TextureLoader, which checks
    // the header's AssetID — defined in texture_registry.cpp
    static Handle Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer);
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyTexture(handle); }
};

using TextureRegistry = ResourceRegistry<AssetID, TextureTraits>;