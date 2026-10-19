#pragma once

#include "color_math.hpp"
#include "types.hpp"

#include <cmath>
#include <cstdint>

// -- Lighting math (Lighting, step 5; PBR steps 4 and 5) ----------------------------
// The CPU copy of shaders/lighting_common.hlsl: the point-light falloff, the
// GGX BRDF, normal-map perturbation and the ambient light (hemisphere
// diffuse + specular). The shader
// uses the HLSL versions; this file exists so engine.tests can pin them down
// (test_gpu_constants.cpp, "Lighting math"). Change both files together.
//
// Units: a light's colour times its intensity is the radiance a surface
// facing it head-on receives (no 1/pi on the diffuse term), so a white
// directional light of intensity 1 on a white, fully rough dielectric gives
// about 1. The specular term is multiplied by pi to stay in the same units.
//
// BRDF (PBR step 4): Cook-Torrance with the GGX distribution, the
// height-correlated Smith-GGX visibility and Schlick Fresnel, plus Lambert
// diffuse weighted by (1 - F) * (1 - metallic), so diffuse and specular
// never add up to more light than came in. Metallic-roughness model (glTF):
//   F0      = lerp(0.04, albedo, metallic)
//   alpha   = roughness^2 (perceptual roughness squared)

namespace nox::render {

    /// Reflectance at normal incidence of every dielectric (4%, glTF)
    inline constexpr float kDielectricF0 = 0.04f;

    /// Perceptual roughness below this is raised to it: at 0 the GGX lobe is
    /// a delta that a point light can't hit (and the maths divides by 0)
    inline constexpr float kMinRoughness = 0.045f;

    inline constexpr float kPi = 3.14159265358979f;

    /// What the BRDF needs to know about a surface point.
    struct BrdfSurface {
        vec3  albedo    = {1.f, 1.f, 1.f}; ///< Linear base colour.
        float metallic  = 0.f;             ///< 0-1.
        float roughness = 0.5f;            ///< 0-1, perceptual.
    };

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

    namespace detail {
        inline float Dot(const vec3& a, const vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        inline float Saturate(const float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
        inline vec3  Normalized(const vec3& v, const vec3& fallback) {
            const float lenSq = Dot(v, v);
            if (!(lenSq > 1e-12f)) return fallback;
            const float inv = 1.f / std::sqrt(lenSq);
            return {v.x * inv, v.y * inv, v.z * inv};
        }
    }

    /// GGX (Trowbridge-Reitz) normal distribution. @p a = alpha (roughness^2).
    inline float DistributionGgx(const float ndoth, const float a) {
        const float a2 = a * a;
        const float d  = ndoth * ndoth * (a2 - 1.f) + 1.f;
        return a2 / (kPi * d * d);
    }

    /// Height-correlated Smith-GGX visibility: G / (4 N.L N.V) in one term.
    inline float VisibilitySmithGgx(const float ndotl, const float ndotv, const float a) {
        const float a2 = a * a;
        const float gv = ndotl * std::sqrt(ndotv * ndotv * (1.f - a2) + a2);
        const float gl = ndotv * std::sqrt(ndotl * ndotl * (1.f - a2) + a2);
        return 0.5f / (gv + gl);
    }

    /// Schlick's Fresnel, one channel.
    inline float FresnelSchlick(const float f0, const float vdoth) {
        const float m  = 1.f - detail::Saturate(vdoth);
        const float m2 = m * m;
        return f0 + (1.f - f0) * (m2 * m2 * m);
    }

    /// Cook-Torrance GGX specular plus energy-conserving Lambert diffuse for
    /// one light, times N.L. All vectors unit length; @p l points from the
    /// surface towards the light, @p v towards the camera.
    inline vec3 Brdf(const vec3& n, const vec3& v, const vec3& l, const BrdfSurface& s) {
        using namespace detail;
        const float ndotl = Dot(n, l);
        if (!(ndotl > 0.f)) return {};

        // A camera behind the surface (normal maps, interpolated normals) is
        // treated as grazing, not as negative
        const float ndotv = std::fmax(Dot(n, v), 1e-4f);
        // v == -l: no half vector, so no specular (and no NaN)
        const vec3  hv      = {v.x + l.x, v.y + l.y, v.z + l.z};
        const bool  hasHalf = Dot(hv, hv) > 1e-12f;
        const vec3  h       = Normalized(hv, n);
        const float ndoth   = Saturate(Dot(n, h));
        const float vdoth   = Saturate(Dot(v, h));

        const float metallic  = Saturate(s.metallic);
        float       roughness = Saturate(s.roughness);
        roughness             = roughness < kMinRoughness ? kMinRoughness : roughness;
        const float a         = roughness * roughness;

        const float dv = hasHalf ? DistributionGgx(ndoth, a) * VisibilitySmithGgx(ndotl, ndotv, a) * kPi : 0.f;

        const float albedo[3] = {s.albedo.x, s.albedo.y, s.albedo.z};
        float       out[3];
        for (int c = 0; c < 3; ++c) {
            const float f0       = kDielectricF0 + (albedo[c] - kDielectricF0) * metallic;
            const float f        = FresnelSchlick(f0, vdoth);
            const float diffuse  = albedo[c] * (1.f - metallic) * (1.f - f);
            const float specular = dv * f;
            out[c]               = (diffuse + specular) * ndotl;
        }
        return {out[0], out[1], out[2]};
    }

    /// The shading normal from a tangent-space normal-map sample.
    /// @param n        Geometry normal, unit length.
    /// @param t        Tangent (along +U), any length, roughly perpendicular to n.
    /// @param sign     Bitangent sign: the vertex tangent's w times the sign of
    ///                 the world matrix's determinant (mirrored instances).
    /// @param sample   The texture's RGB (0-1), +Y up (glTF / OpenGL).
    /// @param strength Scales the map's X and Y; 0 gives n.
    /// @return Unit length. n itself when the tangent is degenerate.
    inline vec3 PerturbNormal(const vec3& n, const vec3& t, const float sign, const vec3& sample,
                              const float strength) {
        using namespace detail;
        // Gram-Schmidt: the interpolated tangent is no longer exactly perpendicular
        const float tn = Dot(t, n);
        const vec3  to = {t.x - n.x * tn, t.y - n.y * tn, t.z - n.z * tn};
        if (!(Dot(to, to) > 1e-12f)) return n;
        const vec3 T = Normalized(to, n);
        const float s = sign < 0.f ? -1.f : 1.f;
        const vec3  B = {s * (n.y * T.z - n.z * T.y), s * (n.z * T.x - n.x * T.z), s * (n.x * T.y - n.y * T.x)};

        const float x = (sample.x * 2.f - 1.f) * strength;
        const float y = (sample.y * 2.f - 1.f) * strength;
        const float z = sample.z * 2.f - 1.f;
        return Normalized({T.x * x + B.x * y + n.x * z, T.y * x + B.y * y + n.y * z, T.z * x + B.z * y + n.z * z}, n);
    }

    /// Hemisphere ambient: @p ground for normals pointing straight down,
    /// @p sky straight up, blended linearly on the normal's Y in between.
    inline vec3 HemisphereAmbient(const vec3& n, const vec3& sky, const vec3& ground) {
        float t = n.y * 0.5f + 0.5f;
        t       = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        return {ground.x + (sky.x - ground.x) * t, ground.y + (sky.y - ground.y) * t,
                ground.z + (sky.z - ground.z) * t};
    }

    // -- Ambient light (PBR step 5) ------------------------------------------
    // The hemisphere is the whole environment for now (no cubemap yet), so
    // ambient specular is the hemisphere seen along the reflection vector,
    // weighted by the split-sum environment BRDF. Without it metals, which
    // have no diffuse, are black wherever no light hits them directly.

    /// Split-sum environment BRDF, Karis' analytic fit ("Physically Based
    /// Shading on Mobile", 2014): the fraction of the environment a surface
    /// reflects towards the camera, per channel, for reflectance @p f0.
    /// Clamped to 0-1 (the raw fit goes slightly negative for F0 near 0).
    inline vec3 EnvBrdfApprox(const vec3& f0, const float roughness, const float ndotv) {
        const float r[4] = {roughness * -1.f + 1.f, roughness * -0.0275f + 0.0425f, roughness * -0.572f + 1.04f,
                            roughness * 0.022f - 0.04f};
        const float a004 = std::fmin(r[0] * r[0], std::exp2(-9.28f * ndotv)) * r[0] + r[1];
        const float a    = -1.04f * a004 + r[2];
        const float b    = 1.04f * a004 + r[3];
        // The fit dips just below 0 for F0 near 0 at high roughness: clamp, or
        // a black surface would subtract light
        return {detail::Saturate(f0.x * a + b), detail::Saturate(f0.y * a + b), detail::Saturate(f0.z * a + b)};
    }

    /// The direction a rough reflection mostly comes from: the mirror
    /// direction for smooth surfaces, bending towards the normal as they get
    /// rougher (Frostbite, Lagarde & de Rousiers 2014). Unit length.
    inline vec3 SpecularDominantDir(const vec3& n, const vec3& r, const float roughness) {
        const float a      = roughness * roughness;
        const float smooth = (1.f - a) * (std::sqrt(1.f - a) + a);
        return detail::Normalized({n.x + (r.x - n.x) * smooth, n.y + (r.y - n.y) * smooth, n.z + (r.z - n.z) * smooth},
                                  n);
    }

    /// How much of the ambient occlusion applies to specular (Lagarde): less
    /// at grazing angles and on smooth surfaces. 1 when @p ao is 1.
    inline float SpecularOcclusion(const float ndotv, const float ao, const float roughness) {
        const float a = roughness * roughness;
        return detail::Saturate(std::pow(ndotv + ao, std::exp2(-16.f * a - 1.f)) - 1.f + ao);
    }

    /// All ambient light reaching the camera from one surface point: diffuse
    /// (hemisphere at the normal, no diffuse for metals) plus specular
    /// (hemisphere along the dominant reflection direction times the
    /// environment BRDF), each darkened by its occlusion.
    /// @p n, @p v unit length, @p v towards the camera; @p ao 0-1.
    inline vec3 AmbientLighting(const vec3& n, const vec3& v, const BrdfSurface& s, const float ao, const vec3& sky,
                                const vec3& ground) {
        using namespace detail;
        const float metallic  = Saturate(s.metallic);
        float       roughness = Saturate(s.roughness);
        roughness             = roughness < kMinRoughness ? kMinRoughness : roughness;
        const float ndotv     = std::fmax(Dot(n, v), 1e-4f);
        const float occlusion = Saturate(ao);

        const vec3 f0  = {kDielectricF0 + (s.albedo.x - kDielectricF0) * metallic,
                          kDielectricF0 + (s.albedo.y - kDielectricF0) * metallic,
                          kDielectricF0 + (s.albedo.z - kDielectricF0) * metallic};
        const vec3 env = EnvBrdfApprox(f0, roughness, ndotv);

        // reflect(-v, n) = 2 (n.v) n - v
        const float nv2 = 2.f * Dot(n, v);
        const vec3  r   = {nv2 * n.x - v.x, nv2 * n.y - v.y, nv2 * n.z - v.z};
        const vec3  spec = HemisphereAmbient(SpecularDominantDir(n, r, roughness), sky, ground);
        const vec3  diff = HemisphereAmbient(n, sky, ground);

        const float so = SpecularOcclusion(ndotv, occlusion, roughness);
        const float kd = (1.f - metallic) * occlusion;
        // The diffuse share is what the specular didn't take (1 - env)
        return {diff.x * s.albedo.x * kd * (1.f - env.x) + spec.x * env.x * so,
                diff.y * s.albedo.y * kd * (1.f - env.y) + spec.y * env.y * so,
                diff.z * s.albedo.z * kd * (1.f - env.z) + spec.z * env.z * so};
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