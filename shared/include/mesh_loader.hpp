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
//     version mismatch, out-of-memory, GPU upload failure).

namespace MeshLoader {
    // Load a .noxmesh file and uploads it to the GPU.
    // path - null-terminated path to the .noxmesh file
    // renderer - must eb a valid, initialized IRenderer
    // returns INVALID_MESH on failure; caller owns the handle
    MeshHandle Load(const char* path, IRenderer* renderer);
} // namespace MeshLoader
