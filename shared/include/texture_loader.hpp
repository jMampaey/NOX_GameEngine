#pragma once

#include "i_renderer.hpp"
#include "types.hpp"

// ── TextureLoader ──────────────────────────────────────────────────────────
//
// Loads a .noxtex file from disk and uploads it to the GPU via IRenderer.
//
// Contract:
//   - Call only outside BeginOffscreen/EndOffscreen — UploadTexture submits
//     GPU work immediately and is not safe to interleave with draw recording.
//   - The returned TextureHandle must be released via IRenderer::DestroyTexture
//     before the renderer shuts down.
//   - Returns INVALID_TEXTURE on any failure (file not found, wrong magic,
//     version mismatch, AssetID mismatch, out-of-memory, GPU upload failure).
//     Nothing is uploaded when the header is rejected.

namespace TextureLoader {

    // Load a .noxtex file and upload it to the GPU.
    // path     — null-terminated path to the .noxtex file
    // renderer — must be a valid, initialised IRenderer
    // expected — the AssetID the file must contain. The registries always pass it.
    //            INVALID_ASSET skips the identity check — for tools and format tests only.
    // Returns INVALID_TEXTURE on failure; caller owns the handle.
    TextureHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET);

} // namespace TextureLoader
