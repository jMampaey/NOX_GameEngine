#pragma once
#include "i_renderer.hpp"
#include "types.hpp"

/// @file
/// Loads .noxmesh files and uploads them to the GPU.

/// Loads a .noxmesh file from disk and uploads it to the GPU through IRenderer.
///
/// Contract:
/// - Call only outside BeginOffscreen/EndOffscreen: UploadMesh submits GPU
///   work immediately and is not safe to interleave with draw recording.
/// - The returned MeshHandle must be released with IRenderer::DestroyMesh
///   before the renderer shuts down.
/// - Nothing is uploaded when the header is rejected.
///
/// @todo confirm: IRenderer's call-sequence contract says uploads are safe at
/// any time, including mid-frame. If that's right, drop the first rule above
/// (and the same one in TextureLoader).
namespace MeshLoader {
    /// Loads a .noxmesh file and uploads it to the GPU.
    /// @param path     Null-terminated path to the .noxmesh file.
    /// @param renderer A valid, initialised renderer.
    /// @param expected The AssetID the file must contain; the registries always
    ///                 pass it. INVALID_ASSET skips the identity check, for
    ///                 tools and format tests only.
    /// @return The mesh (the caller owns it), or INVALID_MESH on any failure:
    ///         file not found, wrong magic, version mismatch, AssetID mismatch,
    ///         out of memory, or GPU upload failure.
    MeshHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET);
} // namespace MeshLoader