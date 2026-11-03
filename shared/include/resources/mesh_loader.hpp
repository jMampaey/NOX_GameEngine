#pragma once
#include "i_renderer.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"

#include <vector>

/// @file
/// Loads .noxmesh files and uploads them to the GPU.

/// Loads a .noxmesh file from disk and uploads it to the GPU through IRenderer.
///
/// Contract:
/// - Safe at any time, mid-frame included: IRenderer::UploadMesh runs on the
///   renderer's own upload list and finishes before it returns. The registries
///   still load in FlushPending, before the frame, to keep frames even.
/// - The returned MeshHandle must be released with IRenderer::DestroyMesh
///   before the renderer shuts down.
/// - Nothing is uploaded when the header or the submesh table is rejected.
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
    /// @return The mesh (the caller owns it), or INVALID_MESH on any failure:
    ///         file not found, wrong magic, version mismatch, AssetID mismatch,
    ///         an invalid submesh table (IsValidSubmeshTable), a short file, out
    ///         of memory, or GPU upload failure.
    MeshHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET,
                    std::vector<NoxSubmesh>* outSubmeshes = nullptr);
} // namespace MeshLoader