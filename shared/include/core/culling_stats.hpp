#pragma once

#include <cstdint>

/// How many meshes frustum culling kept and dropped in one frame, summed over
/// every view. See IRenderer::GetCullingStats().
struct CullingStats {
    uint32_t submitted = 0; ///< DrawMesh calls that reached the frustum test.
    uint32_t drawn     = 0; ///< Of those, drawn (every one with culling off).
    uint32_t culled    = 0; ///< Of those, outside the view's frustum and skipped.
};