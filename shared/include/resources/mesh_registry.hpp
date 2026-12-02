#pragma once

#include "types.hpp"
#include "i_renderer.hpp"
#include "nox_mesh.hpp"
#include "resource_registry.hpp"

#include <unordered_map>
#include <vector>

/// @file
/// MeshRegistry: AssetID to GPU mesh handle, plus each mesh's submesh table and skeleton.

class MaterialRegistry;
class MeshRegistry;

/// Maximum number of meshes in a MeshRegistry.
constexpr uint32_t MESH_REGISTRY_CAPACITY = 64;

/// What MeshTraits::Load and Destroy work with: the renderer, and the
/// registry whose submesh tables they keep in step with the handles.
struct MeshLoadContext {
    IRenderer*    renderer = nullptr; ///< Uploads and destroys meshes.
    MeshRegistry* owner    = nullptr; ///< Receives each loaded mesh's submesh table and skeleton.
};

/// ResourceRegistry traits for meshes.
struct MeshTraits {
    using Handle  = MeshHandle;      ///< GPU mesh handle.
    using Context = MeshLoadContext; ///< Renderer + owning registry.

    static constexpr Handle      kInvalid  = INVALID_MESH;           ///< The invalid handle.
    static constexpr uint32_t    kCapacity = MESH_REGISTRY_CAPACITY; ///< Maximum number of meshes.
    static constexpr const char* kName     = "MeshRegistry";         ///< Log prefix.

    /// Builds the cooked path and loads it through MeshLoader, which checks
    /// the header's AssetID, and hands the submesh table and skeleton to the registry.
    ///
    /// Defined in mesh_registry.cpp to keep the loader out of this shared header.
    /// @param id         The mesh asset.
    /// @param cookedRoot Folder holding the cooked assets.
    /// @param ctx        Renderer and registry.
    /// @return The mesh, or INVALID_MESH on failure.
    static Handle Load(const AssetID& id, const char* cookedRoot, MeshLoadContext* ctx);

    /// Destroys a mesh through the renderer and forgets its submesh table and skeleton.
    /// @param handle Mesh to destroy.
    /// @param ctx    Renderer and registry.
    static void Destroy(Handle handle, MeshLoadContext* ctx);
};

/// Maps AssetIDs to GPU mesh handles, and keeps each loaded mesh's submeshes and skeleton.
///
/// The cooked file for an ID is `<cookedRoot>/<uuid>.noxmesh` (MakeCookedPath)
/// and must carry the same ID in its header, or the load is rejected. Loading,
/// failed-load retry, hot reload and the thread contract are documented on
/// ResourceRegistry; every method here forwards to it.
///
/// **Submeshes** (glTF import step 3): GetSubmeshes() returns the table the
/// mesh was cooked with: index ranges and the material each is drawn with by
/// default. A hot reload replaces the table together with the handle.
///
/// **Skeleton** (Skeletal animation): GetSkeleton() returns the skeleton a
/// skinned mesh was cooked for, so whatever animates it knows which
/// skeleton's pose to build. Replaced together with the handle, like the table.
///
/// @code
/// registry.Init("assets");                           // cooked folder, once
/// MeshHandle cube = registry.Load(cubeId, renderer);
///
/// registry.MarkStale(cubeId);                        // on EVENT_ASSET_UPDATED
/// registry.FlushPending(renderer, &materials);       // top of the frame, before materials
///
/// MeshHandle h = registry.Get(cubeId);
/// if (h != INVALID_MESH) renderer->DrawMesh(h, world);
/// @endcode
class MeshRegistry {
public:
    using Handle = MeshHandle; ///< GPU mesh handle.

    static constexpr Handle   kInvalid  = INVALID_MESH;           ///< The invalid handle.
    static constexpr uint32_t kCapacity = MESH_REGISTRY_CAPACITY; ///< Maximum number of registered meshes.

    MeshRegistry() = default;
    MeshRegistry(const MeshRegistry&)            = delete;
    MeshRegistry& operator=(const MeshRegistry&) = delete;

    /// Sets the cooked-asset folder; see ResourceRegistry::Init.
    /// @param cookedRoot Folder holding the cooked assets.
    void Init(const char* cookedRoot) { m_registry.Init(cookedRoot); }

    /// @return The folder set with Init().
    [[nodiscard]] const std::string& Root() const { return m_registry.Root(); }

    /// Registers a mesh and loads it now; see ResourceRegistry::Load.
    /// @param id       The mesh asset.
    /// @param renderer Renderer to upload to; must not be null.
    /// @return The mesh, or INVALID_MESH.
    Handle Load(const AssetID& id, IRenderer* renderer);

    /// Registers a mesh to load at the next FlushPending(); see ResourceRegistry::Request.
    /// @param id The mesh asset.
    void Request(const AssetID& id) { m_registry.Request(id); }

    /// @param id The mesh asset. @return Its handle, or INVALID_MESH when unknown or not loaded.
    [[nodiscard]] Handle Get(const AssetID& id) const { return m_registry.Get(id); }

    /// @param id The mesh asset. @return True if FlushPending() will (re)load it.
    [[nodiscard]] bool IsPending(const AssetID& id) const { return m_registry.IsPending(id); }

    /// Schedules a reload at the next FlushPending(); see ResourceRegistry::MarkStale.
    /// @param id The mesh asset.
    void MarkStale(const AssetID& id) { m_registry.MarkStale(id); }

    /// (Re)loads every requested or stale mesh; see ResourceRegistry::FlushPending.
    ///
    /// With @p materials, the default materials of every mesh loaded since
    /// the last call are requested from it, so drawing a mesh is enough to
    /// get its materials. Call before MaterialRegistry's FlushPending so they
    /// load in the same frame (the order is meshes, materials, textures).
    /// @param renderer  Renderer to upload to; null does nothing.
    /// @param materials Registry to request default materials from; may be null.
    void FlushPending(IRenderer* renderer, MaterialRegistry* materials = nullptr);

    /// Unloads one mesh; see ResourceRegistry::Unload.
    /// @param id       The mesh asset.
    /// @param renderer Renderer that owns it.
    void Unload(const AssetID& id, IRenderer* renderer);

    /// Unloads every mesh; see ResourceRegistry::Shutdown.
    /// @param renderer Renderer that owns them.
    void Shutdown(IRenderer* renderer);

    /// Visits every loaded mesh.
    /// @tparam Fn Callable as `fn(const AssetID&, MeshHandle)`.
    /// @param fn  Called once per loaded mesh.
    template<typename Fn>
    void ForEach(Fn&& fn) const { m_registry.ForEach(static_cast<Fn&&>(fn)); }

    /// @return Number of registered meshes, including failed loads.
    [[nodiscard]] uint32_t Count() const { return m_registry.Count(); }

    /// Returns a loaded mesh's submesh table.
    ///
    /// The pointer stays valid until the mesh is reloaded or unloaded.
    /// @param id             The mesh asset.
    /// @param[out] outCount  Receives the number of submeshes (at least 1 for a
    ///                       loaded mesh); 0 when it isn't loaded. May be null.
    /// @return The table, or nullptr when the mesh isn't loaded.
    [[nodiscard]] const NoxSubmesh* GetSubmeshes(const AssetID& id, uint32_t* outCount) const;

    /// Returns the skeleton a loaded skinned mesh was cooked for.
    /// @param id The mesh asset.
    /// @return The skeleton asset, or INVALID_ASSET for a static mesh or one that isn't loaded.
    [[nodiscard]] AssetID GetSkeleton(const AssetID& id) const;

private:
    friend struct MeshTraits;

    ResourceRegistry<AssetID, MeshTraits>                     m_registry;
    std::unordered_map<MeshHandle, std::vector<NoxSubmesh>> m_submeshes;  // by handle: a reload swaps both
    std::unordered_map<MeshHandle, AssetID>                   m_skeletons;  // skinned meshes only
    std::vector<MeshHandle>                                   m_justLoaded; // since the last FlushPending
};