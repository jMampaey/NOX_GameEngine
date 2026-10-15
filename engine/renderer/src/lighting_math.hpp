#pragma once

#include "color_math.hpp"
#include "types.hpp"

#include <cmath>
#include <cstdint>

// -- Lighting math (Lighting, step 5) ----------------------------------------
// The CPU copy of shaders/lighting_common.hlsl: the point-light falloff, the
// BRDF and the hemisphere ambient. The shader uses the HLSL versions; this
// file exists so engine.tests can pin them down (test_lighting_math.cpp).
// Change both files together.
//
// Units: a light's colour times its intensity is the radiance a surface
// facing it head-on receives (no 1/pi in the BRDF), so a white directional
// light of intensity 1 on a white surface gives exactly 1.

namespace nox::render {

    /// Blinn-Phong exponent and strength, the same for every material until
    /// PBR replaces Brdf() with GGX (roadmap: PBR materials).
    inline constexpr float kSpecularPower    = 32.f;
    inline constexpr float kSpecularStrength = 0.25f;

    /// Point-light falloff: inverse square, smoothly windowed to exactly 0 at
    /// @p range (the UE4 formula): saturate(1 - (d/r)^4)^2 / (d^2 + 1).
    /// The +1 keeps it finite at the light (1 at d = 0). 0 for range <= 0.
    inline float PointLightFalloff(const float distance, const float range) {
        if (!(range > 0.f)) return 0.f;
        const float d      = distance < 0.f ? 0.f : distance;
        const float ratio  = d / range;
        const float r4     = ratio * ratio * ratio * ratio;
        float       window = 1.f - r4;
        window             = window < 0.f ? 0.f : (window > 1.f ? 1.f : window);
        return window * window / (d * d + 1.f);
    }

    /// Lambert diffuse plus Blinn-Phong specular for one light, per channel:
    /// (albedo + specular) * N.L. All vectors unit length; @p l points from
    /// the surface towards the light, @p v towards the camera.
    inline vec3 Brdf(const vec3& n, const vec3& v, const vec3& l, const vec3& albedo) {
        const float ndotl = n.x * l.x + n.y * l.y + n.z * l.z;
        if (!(ndotl > 0.f)) return {};

        vec3        h   = {v.x + l.x, v.y + l.y, v.z + l.z};
        const float len = std::sqrt(h.x * h.x + h.y * h.y + h.z * h.z);
        float       spec = 0.f;
        if (len > 1e-6f) {
            h                 = {h.x / len, h.y / len, h.z / len};
            const float ndoth = n.x * h.x + n.y * h.y + n.z * h.z;
            if (ndoth > 0.f) spec = kSpecularStrength * std::pow(ndoth, kSpecularPower);
        }
        return {(albedo.x + spec) * ndotl, (albedo.y + spec) * ndotl, (albedo.z + spec) * ndotl};
    }

    /// Hemisphere ambient: @p ground for normals pointing straight down,
    /// @p sky straight up, blended linearly on the normal's Y in between.
    inline vec3 HemisphereAmbient(const vec3& n, const vec3& sky, const vec3& ground) {
        float t = n.y * 0.5f + 0.5f;
        t       = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        return {ground.x + (sky.x - ground.x) * t, ground.y + (sky.y - ground.y) * t,
                ground.z + (sky.z - ground.z) * t};
    }

    /// A packed RGBA8 sRGB colour (R in the low byte, alpha ignored) as
    /// linear RGB, times @p scale.
    inline vec3 PackedSrgbToLinear(const uint32_t packed, const float scale = 1.f) {
        const float r = static_cast<float>((packed >> 0) & 0xFF) / 255.f;
        const float g = static_cast<float>((packed >> 8) & 0xFF) / 255.f;
        const float b = static_cast<float>((packed >> 16) & 0xFF) / 255.f;
        return {SrgbToLinear(r) * scale, SrgbToLinear(g) * scale, SrgbToLinear(b) * scale};
    }

} // namespace nox::render