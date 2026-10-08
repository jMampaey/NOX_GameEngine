#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

// ── MeshRegistry ───────────────────────────────────────────────────────────
//
// Maps AssetIDs to GPU mesh handles. The cooked file for an ID is
// "<cookedRoot>/<uuid>.noxmesh" (MakeCookedPath) and must carry the same ID in
// its header, or the load is rejected. The behaviour (loading, failed-load
// retry, hot reload, thread contract) is documented on ResourceRegistry in
// resource_registry.hpp.
//
// Usage:
//   registry.Init("assets");                           // cooked folder, once
//   MeshHandle cube = registry.Load(cubeId, renderer);
//
//   registry.MarkStale(cubeId);                        // EVENT_ASSET_UPDATED
//   registry.FlushPending(renderer);                   // top of the frame
//
//   MeshHandle h = registry.Get(cubeId);
//   if (h != INVALID_MESH) renderer->DrawMesh(h, world);

constexpr uint32_t MESH_REGISTRY_CAPACITY = 64;

struct MeshTraits {
    using Handle  = MeshHandle;
    using Context = IRenderer;

    static constexpr Handle      kInvalid  = INVALID_MESH;
    static constexpr uint32_t    kCapacity = MESH_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "MeshRegistry";

    // Builds the cooked path and loads it through MeshLoader, which checks the
    // header's AssetID — defined in mesh_registry.cpp to keep the loader out
    // of this shared header
    static Handle Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer);
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyMesh(handle); }
};

using MeshRegistry = ResourceRegistry<AssetID, MeshTraits>;
