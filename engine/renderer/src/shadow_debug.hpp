#pragma once

#include "cascade_math.hpp"
#include "i_renderer.hpp" // ShadowCascadeBounds

#include <cstdint>

// ── Shadow debugging (roadmap: Shadows, step 5) ────────────────────────────
// Cascades as boxes to draw (IRenderer::GetShadowCascadeBounds), without
// D3D12, so engine.tests checks them (test_shadow_debug.cpp). The Shadow
// Cascades view mode is in mesh_shader.hlsl; the Shadows timing pass is
// RenderPass::Shadows.

namespace nox::render {

    static_assert(ShadowCascadeBounds::kMaxCascades == kMaxShadowCascades,
                  "ShadowCascadeBounds holds every cascade the renderer can build");

    /// The eight world-space corners of a cascade's receiving box: a cube of
    /// half-size `radius` around its (snapped) centre, aligned with the light.
    /// Corner i: bit 0 + right, bit 1 + up, bit 2 + along the light.
    /// @param lightView The cascades' LightViewMatrix: its columns are the light's axes.
    inline void CascadeBoxCorners(const ShadowCascade& cascade, const mat4& lightView, vec3 out[8]) {
        const vec3 right   = {lightView.m[0][0], lightView.m[1][0], lightView.m[2][0]};
        const vec3 up      = {lightView.m[0][1], lightView.m[1][1], lightView.m[2][1]};
        const vec3 forward = {lightView.m[0][2], lightView.m[1][2], lightView.m[2][2]};
        const float r      = cascade.radius;
        for (uint32_t i = 0; i < 8; ++i) {
            const float sx = (i & 1) ? r : -r;
            const float sy = (i & 2) ? r : -r;
            const float sz = (i & 4) ? r : -r;
            out[i] = {cascade.center.x + right.x * sx + up.x * sy + forward.x * sz,
                      cascade.center.y + right.y * sx + up.y * sy + forward.y * sz,
                      cascade.center.z + right.z * sx + up.z * sy + forward.z * sz};
        }
    }

    /// Every cascade's box and splits; count 0 for invalid cascades.
    inline void MakeShadowCascadeBounds(const ShadowCascades& cascades, ShadowCascadeBounds* out) {
        if (!out) return;
        *out = {};
        if (!cascades.valid) return;
        const uint32_t n = cascades.count < kMaxShadowCascades ? cascades.count : kMaxShadowCascades;
        for (uint32_t i = 0; i < n; ++i) {
            CascadeBoxCorners(cascades.cascades[i], cascades.lightView, out->corners[i]);
            out->splitNear[i] = cascades.cascades[i].splitNear;
            out->splitFar[i]  = cascades.cascades[i].splitFar;
        }
        out->count = n;
    }

} // namespace nox::render