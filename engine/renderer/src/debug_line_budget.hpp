#pragma once

#include <cstdint>

// -- Debug line budget ----------------------------------------------------------
// How many points of one DrawDebugLines call fit in the frame's line buffer
// (MAX_DEBUG_LINE_VERTS, shared by all views). No D3D12, so engine.tests
// checks it without a GPU (test_debug_draw_lines.cpp).

namespace nox::render {

    /// The points of a DrawDebugLines call that are drawn: whole segments only
    /// (a trailing odd point is dropped), cut to what is left of the budget,
    /// still even. 0 when nothing fits.
    /// @param pointCount Points in the call.
    /// @param used       Points already used this frame.
    /// @param budget     Points per frame.
    constexpr uint32_t DebugLinePointsToDraw(uint32_t pointCount, const uint32_t used, const uint32_t budget) {
        pointCount &= ~1u;
        const uint32_t remaining = used < budget ? budget - used : 0u;
        if (pointCount > remaining) pointCount = remaining & ~1u;
        return pointCount;
    }

} // namespace nox::render