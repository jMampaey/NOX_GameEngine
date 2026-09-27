#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

// ── MeshRegistry ───────────────────────────────────────────────────────────
//
// Maps cooked .noxmesh paths to GPU handles. Centralises all mesh lifetime
// management so game code never touches the upload/destroy calls directly.
// The behaviour (loading, failed-load retry, hot reload, thread contract) is
// documented on ResourceRegistry in resource_registry.hpp.
//
// Usage:
//   // Init
//   MeshHandle cube = registry.Load("assets/cube.noxmesh", renderer);
//
//   // Asset updated (main thread, via the event bus)
//   registry.MarkStale("assets/cube.noxmesh");
//
//   // Top of the frame — before any DrawMesh calls
//   registry.FlushPending(renderer);
//
//   // Draw
//   MeshHandle h = registry.Get("assets/cube.noxmesh");
//   if (h != INVALID_MESH) renderer->DrawMesh(h, world);

constexpr uint32_t MESH_REGISTRY_CAPACITY = 64;

struct MeshTraits {
    using Handle  = MeshHandle;
    using Context = IRenderer;

    static constexpr Handle      kInvalid  = INVALID_MESH;
    static constexpr uint32_t    kCapacity = MESH_REGISTRY_CAPACITY;
    static constexpr const char* kName     = "MeshRegistry";

    // Reads the .noxmesh through MeshLoader — defined in mesh_registry.cpp so
    // the loader stays out of this shared header
    static Handle Load(const ResourcePath& path, IRenderer* renderer);
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyMesh(handle); }
};

using MeshRegistry = ResourceRegistry<ResourcePath, MeshTraits>;