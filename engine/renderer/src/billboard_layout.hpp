#pragma once

#include "billboard.hpp"

#include <cmath>
#include <cstdint>

// ── billboard_layout.hpp ───────────────────────────────────────────────────
//
// The CPU half of IRenderer::DrawBillboards (roadmap: Editor billboards,
// step 1): turning Billboard items into GPU instances. No D3D12 here, so
// engine.tests checks it without a GPU (test_billboards.cpp).
//
// Pixel space is the same as debug text: pixels relative to the anchor's
// position on screen, x right and y down, every corner on a whole pixel.

namespace nox::render {

    // One billboard for the GPU: a per-instance vertex. Matches the input
    // layout in D3D12Renderer::CreateBillboardPipeline.
    struct BillboardInstance {
        float anchor[3]; // world space
        float tint[4];   // RGBA
        float rect[4];   // x0, y0, x1, y1: pixels from the anchor on screen, y down
        float uv[4];     // u0, v0, u1, v1
    };
    static_assert(sizeof(BillboardInstance) == 15 * sizeof(float), "BillboardInstance must stay tightly packed");

    // Whole-pixel edge length: rounded, clamped to 1..kMaxBillboardPixels.
    // NaN and anything below 1 give 1.
    inline float BillboardEdgePixels(const float sizePixels) {
        if (!(sizePixels >= 1.f)) return 1.f; // NaN too
        if (sizePixels > kMaxBillboardPixels) return kMaxBillboardPixels;
        return std::floor(sizePixels + 0.5f);
    }

    // The square around the anchor in pixel space. Odd sizes put the extra
    // pixel right / below, so the anchor pixel is always inside.
    inline void BillboardPixelRect(const float sizePixels, float out[4]) {
        const float edge = BillboardEdgePixels(sizePixels);
        const float x0   = -std::floor(edge * 0.5f);
        out[0] = x0;
        out[1] = x0;
        out[2] = x0 + edge;
        out[3] = x0 + edge;
    }

    // A billboard worth drawing: finite position and visible tint alpha
    inline bool IsDrawableBillboard(const Billboard& b) {
        return std::isfinite(b.position.x) && std::isfinite(b.position.y) && std::isfinite(b.position.z) &&
               b.tint.w > 0.f;
    }

    // Writes the drawable items as instances, at most `maxOut` (the frame's
    // remaining budget); the rest are dropped. Returns how many were written.
    inline uint32_t BuildBillboardInstances(const Billboard* items, const uint32_t count, BillboardInstance* out,
                                            const uint32_t maxOut) {
        if (!items || !out) return 0;
        uint32_t written = 0;
        for (uint32_t i = 0; i < count && written < maxOut; ++i) {
            const Billboard& b = items[i];
            if (!IsDrawableBillboard(b)) continue;
            BillboardInstance& inst = out[written++];
            inst.anchor[0] = b.position.x;
            inst.anchor[1] = b.position.y;
            inst.anchor[2] = b.position.z;
            inst.tint[0]   = b.tint.x;
            inst.tint[1]   = b.tint.y;
            inst.tint[2]   = b.tint.z;
            inst.tint[3]   = b.tint.w > 1.f ? 1.f : b.tint.w;
            BillboardPixelRect(b.sizePixels, inst.rect);
            inst.uv[0] = b.uvRect.x;
            inst.uv[1] = b.uvRect.y;
            inst.uv[2] = b.uvRect.z;
            inst.uv[3] = b.uvRect.w;
        }
        return written;
    }

    // DrawBillboards' hidden alpha, clamped to 0..1 (NaN gives 0: hidden parts not drawn)
    inline float ClampHiddenAlpha(const float alpha) {
        if (!(alpha > 0.f)) return 0.f;
        return alpha > 1.f ? 1.f : alpha;
    }

} // namespace nox::render