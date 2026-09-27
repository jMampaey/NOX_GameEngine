#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

// ── TextureRegistry ────────────────────────────────────────────────────────
//
// Maps cooked .noxtex paths to GPU handles. Centralises all texture lifetime
// management so game code never touches the upload/destroy calls directly.
// The behaviour (loading, failed-load retry, hot reload, thread contract) is
// documented on ResourceRegistry in resource_registry.hpp.
//
// Note: a hot reload issues a NEW TextureHandle. Anything that stores a
// texture handle (e.g. a MaterialAsset) must look it up again — Phase 14
// changes MaterialAsset to store an AssetID for exactly this reason.
//
// Usage:
//   TextureHandle brick = registry.Load("assets/brick.noxtex", renderer);
//   registry.MarkStale("assets/brick.noxtex");   // asset updated
//   registry.FlushPending(renderer);             // top of the frame
//   renderer->DrawMesh(mesh, world, Material{registry.Get("assets/brick.noxtex")});
//
//   registry.ForEach([](const ResourcePath& path, TextureHandle h) { ... });

constexpr uint32_t TEXTURE_REGISTRY_CAPACITY = 256;

struct TextureTraits {
    using Handle  = TextureHandle;
    using Context = IRenderer;

    static constexpr Handle      kInvalid  = INVALID_TEXTURE;
    static constexpr uint32_t    kCapacity = TEXTURE_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "TextureRegistry";

    // Reads the .noxtex through TextureLoader — defined in texture_registry.cpp
    static Handle Load(const ResourcePath& path, IRenderer* renderer);
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyTexture(handle); }
};

using TextureRegistry = ResourceRegistry<ResourcePath, TextureTraits>;