#pragma once

#include "cascade_math.hpp"
#include "i_renderer.hpp" // ShadowFilter
#include "math.hpp"
#include "types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

// ── Shadow constants (roadmap: Shadows, step 4) ────────────────────────────
// The C++ side of mesh_shader.hlsl's `cbuffer Shadow : register(b2)`: what a
// receiving pixel needs to read the directional light's shadow map (t6, with
// the comparison sampler s1). Written once per view, after its shadow pass,
// from the same cascades the pass rendered with, and bound for the shading
// pass only. Every field sits at the offset HLSL's cbuffer packing gives it;
// the static_asserts below and engine.tests (test_shadow_receiving.cpp) guard
// that. Change both files together.
//
// A view without shadows gets NoShadowConstants(): cascadeCount 0, and the
// shader returns "fully lit" without touching the shadow map.
//
// The receiver's two biases are world-space offsets of the sampled position,
// both measured in shadow-map texels of the cascade being read (so they look
// the same in every cascade):
//   depth bias  - towards the light: the surface compares as a little nearer
//                 than the depth it wrote, so it doesn't shadow itself (acne);
//   normal bias - along the geometric normal: helps most where the light
//                 grazes the surface, where the depth bias alone isn't enough.
// Too much of either lets shadows detach from their casters (peter-panning).

namespace nox::render {

    /// One cascade as the shader reads it (a float4 each, so the shader can
    /// index them with a loop variable).
    struct GpuCascade {
        float splitFar;  ///< View depth where the cascade ends.
        float bandStart; ///< View depth where its blend band (or the last one's fade) starts.
        float texelSize; ///< World units per shadow-map texel.
        float pad;
    };

    struct alignas(16) ShadowConstants {
        mat4       cascadeViewProj[kMaxShadowCascades]; ///< World -> each cascade's clip space.
        GpuCascade cascades[kMaxShadowCascades];
        uint32_t   cascadeCount;  ///< 0: no shadows in this view (the shader returns 1).
        uint32_t   filterRadius;  ///< PCF taps per side = 2 * radius + 1 (ShadowFilterRadius).
        float      depthBias;     ///< Texels towards the light (DirectionalLightDesc::depthBias).
        float      normalBias;    ///< Texels along the normal (DirectionalLightDesc::normalBias).
        float      mapTexel;      ///< 1 / shadow map resolution: one texel in UV.
        float      pad[3];
    };

    static_assert(sizeof(GpuCascade) == 16);
    static_assert(offsetof(ShadowConstants, cascadeViewProj) == 0);
    static_assert(offsetof(ShadowConstants, cascades) == 256);
    static_assert(offsetof(ShadowConstants, cascadeCount) == 320);
    static_assert(offsetof(ShadowConstants, filterRadius) == 324);
    static_assert(offsetof(ShadowConstants, depthBias) == 328);
    static_assert(offsetof(ShadowConstants, normalBias) == 332);
    static_assert(offsetof(ShadowConstants, mapTexel) == 336);
    static_assert(sizeof(ShadowConstants) == 352);
    static_assert(sizeof(ShadowConstants) <= 512, "two 256-byte CBV slots per view at most");

    /// Constants for a view without shadows: every pixel fully lit.
    inline ShadowConstants NoShadowConstants() {
        ShadowConstants c = {};
        for (auto& m : c.cascadeViewProj) m = Math::Identity();
        return c;
    }

    /// A light's bias as the shader may use it: 0..10 texels, NaN -> 1 (the default).
    inline float SafeShadowBias(const float texels) {
        if (!(texels == texels)) return 1.f;
        return texels < 0.f ? 0.f : (texels > 10.f ? 10.f : texels);
    }

    /// Taps per side of the PCF kernel is 2 * radius + 1: Hard 0, PCF 3x3 1,
    /// PCF 5x5 2. Unknown values read as PCF 3x3, like ShadowSettings::Clamped.
    inline uint32_t ShadowFilterRadius(const ShadowFilter filter) {
        switch (filter) {
            case ShadowFilter::Hard:   return 0;
            case ShadowFilter::PCF5x5: return 2;
            default:                   return 1;
        }
    }

    /// The constants a view's receivers read, from the cascades its shadow
    /// pass rendered. Invalid cascades give NoShadowConstants().
    /// @param resolution The shadow map's texels per side.
    inline ShadowConstants MakeShadowConstants(const ShadowCascades& cascades, const ShadowFilter filter,
                                               const float depthBias, const float normalBias,
                                               const uint32_t resolution) {
        if (!cascades.valid || cascades.count == 0 || resolution == 0) return NoShadowConstants();

        ShadowConstants c = NoShadowConstants();
        const uint32_t  n = cascades.count < kMaxShadowCascades ? cascades.count : kMaxShadowCascades;
        for (uint32_t i = 0; i < n; ++i) {
            const ShadowCascade& src = cascades.cascades[i];
            c.cascadeViewProj[i]     = src.viewProj;
            c.cascades[i].splitFar   = src.splitFar;
            // Same band as cascade_math.cpp (BandStart): the far kCascadeBlendBand of the slice
            c.cascades[i].bandStart  = src.splitFar - kCascadeBlendBand * (src.splitFar - src.splitNear);
            c.cascades[i].texelSize  = src.texelSize;
        }
        c.cascadeCount = n;
        c.filterRadius = ShadowFilterRadius(filter);
        c.depthBias    = SafeShadowBias(depthBias);
        c.normalBias   = SafeShadowBias(normalBias);
        c.mapTexel     = 1.f / static_cast<float>(resolution);
        return c;
    }

    /// The position a receiving pixel looks up, as the shader computes it:
    /// moved @p depthBias texels towards the light and @p normalBias texels
    /// along the (unit) geometric normal. Mirrors ShadowLookupPosition in mesh_shader.hlsl.
    /// @param towardsLight Unit vector from the surface towards the light.
    inline vec3 ShadowLookupPosition(const vec3& worldPos, const vec3& normal, const vec3& towardsLight,
                                     const float texelSize, const float depthBias, const float normalBias) {
        const float d = depthBias * texelSize;
        const float n = normalBias * texelSize;
        return {worldPos.x + towardsLight.x * d + normal.x * n, worldPos.y + towardsLight.y * d + normal.y * n,
                worldPos.z + towardsLight.z * d + normal.z * n};
    }

} // namespace nox::render