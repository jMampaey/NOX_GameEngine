#pragma once

#include "i_renderer.hpp"
#include "types.hpp"

/// @file
/// Loads .noxtex files and uploads them to the GPU.

/// Loads a .noxtex file from disk and uploads it to the GPU through IRenderer.
///
/// Contract:
/// - Call only outside BeginOffscreen/EndOffscreen: UploadTexture submits GPU
///   work immediately and is not safe to interleave with draw recording.
/// - The returned TextureHandle must be released with IRenderer::DestroyTexture
///   before the renderer shuts down.
/// - Nothing is uploaded when the header is rejected.
///
/// @todo confirm: see the matching note on MeshLoader about mid-frame uploads.
namespace TextureLoader {

    /// Loads a .noxtex file and uploads it to the GPU.
    /// @param path     Null-terminated path to the .noxtex file.
    /// @param renderer A valid, initialised renderer.
    /// @param expected The AssetID the file must contain; the registries always
    ///                 pass it. INVALID_ASSET skips the identity check, for
    ///                 tools and format tests only.
    /// @return The texture (the caller owns it), or INVALID_TEXTURE on any
    ///         failure: file not found, wrong magic, version mismatch, AssetID
    ///         mismatch, out of memory, or GPU upload failure.
    TextureHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET);

} // namespace TextureLoader