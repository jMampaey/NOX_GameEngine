#pragma once
#include "i_renderer.hpp"
#include "types.hpp"

// ── MeshLoader ─────────────────────────────────────────────────────────────
//
// Loads a .noxmesh file from disk and uploads it to the GPU via IRenderer.
//
// Contract:
//   - Call only outside BeginOffscreen/EndOffscreen — UploadMesh submits GPU
//     work immediately and is not safe to interleave with draw recording.
//   - The returned MeshHandle must be released via IRenderer::DestroyMesh
//     before the renderer shuts down.
//   - Returns INVALID_MESH on any failure (file not found, wrong magic,
//     version mismatch, AssetID mismatch, out-of-memory, GPU upload failure).
//     Nothing is uploaded when the header is rejected.

namespace MeshLoader {
    // Load a .noxmesh file and upload it to the GPU.
    // path     - null-terminated path to the .noxmesh file
    // renderer - must be a valid, initialised IRenderer
    // expected - the AssetID the file must contain. TRANSITIONAL: INVALID_ASSET
    //            skips the check, for the path-keyed registries until Phase 13
    //            Step 4 makes the ID required.
    // returns INVALID_MESH on failure; caller owns the handle
    MeshHandle Load(const char* path, IRenderer* renderer, AssetID expected = INVALID_ASSET);
} // namespace MeshLoader