#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "resource_registry.hpp"

/// @file
/// MeshRegistry: AssetID to GPU mesh handle.

/// Maximum number of meshes in a MeshRegistry.
constexpr uint32_t MESH_REGISTRY_CAPACITY = 64;

/// ResourceRegistry traits for meshes.
struct MeshTraits {
    using Handle  = MeshHandle; ///< GPU mesh handle.
    using Context = IRenderer;  ///< Uploads and destroys meshes.

    static constexpr Handle      kInvalid  = INVALID_MESH;           ///< The invalid handle.
    static constexpr uint32_t    kCapacity = MESH_REGISTRY_CAPACITY; ///< Maximum number of meshes.
    static constexpr const char* kName     = "MeshRegistry";         ///< Log prefix.

    /// Builds the cooked path and loads it through MeshLoader, which checks the header's AssetID.
    ///
    /// Defined in mesh_registry.cpp to keep the loader out of this shared header.
    /// @param id         The mesh asset.
    /// @param cookedRoot Folder holding the cooked assets.
    /// @param renderer   Renderer to upload to.
    /// @return The mesh, or INVALID_MESH on failure.
    static Handle Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer);

    /// Destroys a mesh through the renderer.
    /// @param handle   Mesh to destroy.
    /// @param renderer Renderer that owns it.
    static void   Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyMesh(handle); }
};

/// Maps AssetIDs to GPU mesh handles.
///
/// The cooked file for an ID is `<cookedRoot>/<uuid>.noxmesh` (MakeCookedPath)
/// and must carry the same ID in its header, or the load is rejected. Loading,
/// failed-load retry, hot reload and the thread contract are documented on
/// ResourceRegistry.
///
/// @code
/// registry.Init("assets");                           // cooked folder, once
/// MeshHandle cube = registry.Load(cubeId, renderer);
///
/// registry.MarkStale(cubeId);                        // on EVENT_ASSET_UPDATED
/// registry.FlushPending(renderer);                   // top of the frame
///
/// MeshHandle h = registry.Get(cubeId);
/// if (h != INVALID_MESH) renderer->DrawMesh(h, world);
/// @endcode
using MeshRegistry = ResourceRegistry<AssetID, MeshTraits>;