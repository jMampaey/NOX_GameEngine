#pragma once
#include "i_renderer.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"

#include <vector>

/// @file
/// Loads .noxmesh files and uploads them to the GPU.

/// A skinned mesh's skin data, as MeshLoader::Load read it (.noxmesh v6).
struct MeshSkinInfo {
    AssetID                    skeleton; ///< The skeleton the joint indices refer to; INVALID_ASSET for a static mesh.
    std::vector<NoxSkinVertex> vertices; ///< One per vertex; empty for a static mesh.

    /// @return True for a skinned mesh.
    [[nodiscard]] bool IsSkinned() const { return skeleton.IsValid(); }
};

/// Loads a .noxmesh file from disk and uploads it to the GPU through IRenderer.
///
/// Contract:
/// - Safe at any time, mid-frame included: IRenderer::UploadMesh runs on the
///   renderer's own upload list and finishes before it returns. The registries
///   still load in FlushPending, before the frame, to keep frames even.
/// - The returned MeshHandle must be released with IRenderer::DestroyMesh
///   before the renderer shuts down.
/// - Nothing is uploaded when the header, the submesh table or the skin
///   stream is rejected.
/// - Reads the current version (v6) and v5 (static, NoxMeshHeaderV5).
/// - Skin data is read and checked but not uploaded yet: the renderer gets its
///   second vertex stream in Skeletal animation step 4. Until then a skinned
///   mesh draws in its bind pose.
namespace MeshLoader {
    /// Loads a .noxmesh file and uploads it to the GPU.
    /// @param path              Null-terminated path to the .noxmesh file.
    /// @param renderer          A valid, initialised renderer.
    /// @param expected          The AssetID the file must contain; the registries
    ///                          always pass it. INVALID_ASSET skips the identity
    ///                          check, for tools and format tests only.
    /// @param[out] outSubmeshes Receives the submesh table on success; may be
    ///                          null. A file without a table (submeshCount 0)
    ///                          gives one entry covering every index with no
    ///                          default material, so a loaded mesh always has
    ///                          at least one submesh.
    /// @param[out] outSkin      Receives the skeleton and skin stream on
    ///                          success (empty for a static mesh); may be null.
    /// @return The mesh (the caller owns it), or INVALID_MESH on any failure:
    ///         file not found, wrong magic, an unreadable version, AssetID
    ///         mismatch, unknown flags, a skinned mesh without a skeleton, an
    ///         invalid submesh table (IsValidSubmeshTable) or skin stream
    ///         (IsValidSkinStream), a short or padded file, out of memory, or
    ///         GPU upload failure.
    MeshHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET,
                    std::vector<NoxSubmesh>* outSubmeshes = nullptr, MeshSkinInfo* outSkin = nullptr);
} // namespace MeshLoader