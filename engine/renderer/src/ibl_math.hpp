#pragma once

#include "lighting_math.hpp"
#include "nox_env.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

// -- Image-based lighting math (HDR environment maps and sky, step 2) --------
// The CPU copy of the IBL branch of AmbientLighting in lighting_common.hlsl
// (step 3). Like lighting_math.hpp, the shader uses the HLSL version and this
// file exists so engine.tests can pin it down (test_ibl_math.cpp). Change
// both together.
//
// Same split-sum structure as the hemisphere ambient, with the three
// ingredients swapped (roadmap: HDR environment maps and sky):
//   diffuse   SH9 irradiance at the normal (NoxEnvEvalSh), not Hemisphere(n)
//   specular  the prefiltered cube along SpecularDominantDir, mip from roughness
//   env BRDF  the BRDF LUT (scale A, bias B: F0 * A + B), not EnvBrdfApprox,
//             plus multi-scatter energy compensation
// Occlusion, SpecularOcclusion and the (1 - env) diffuse share are unchanged.
//
// Multi-scatter (Fdez-Aguera 2019, in Filament's form): single-scattering
// GGX loses the energy that bounces more than once between microfacets,
// which is why rough metals come out too dark. With Ess = A + B (what a
// surface with F0 = 1 reflects, single scatter only) the specular is scaled by
//   1 + F0 * (1 / Ess - 1)
// so a white metal reflects exactly 1 at every roughness, and a dielectric
// (F0 = 0.04) barely changes. Only ambient specular gets it for now; direct
// lights keep the plain Brdf.
//
// The hemisphere path (AmbientLighting, EnvBrdfApprox) is untouched: scenes
// without an environment map render exactly as before.

namespace nox::render {

    /// Width and height of the BRDF LUT (N.V across, roughness down).
    inline constexpr uint32_t kBrdfLutSize = 128;
    /// GGX samples per LUT texel. 128 x 128 x 512: a few tens of ms, once at Init.
    inline constexpr uint32_t kBrdfLutSamples = 512;

    /// One LUT entry: the specular reflectance is `F0 * scale + bias`.
    struct EnvBrdf {
        float scale = 0.f; ///< A: the part that scales with F0.
        float bias  = 0.f; ///< B: the Fresnel part every surface gets at grazing angles.
    };

    namespace detail {
        inline float RadicalInverse(uint32_t bits) {
            bits = (bits << 16u) | (bits >> 16u);
            bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
            bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
            bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
            bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
            return static_cast<float>(bits) * 2.3283064365386963e-10f;
        }
    } // namespace detail

    /// The split-sum environment BRDF at one point, integrated numerically
    /// with the same GGX distribution and height-correlated Smith visibility
    /// as Brdf (so ambient and direct light agree).
    /// @param ndotv     0-1 (clamped to at least 1e-4).
    /// @param roughness Perceptual, 0-1 (raised to kMinRoughness).
    /// @param samples   GGX samples.
    inline EnvBrdf IntegrateEnvBrdf(const float ndotv, const float roughness, const uint32_t samples) {
        const float nv = ndotv < 1e-4f ? 1e-4f : (ndotv > 1.f ? 1.f : ndotv);
        float       r  = roughness < kMinRoughness ? kMinRoughness : (roughness > 1.f ? 1.f : roughness);
        const float a  = r * r;
        const float a2 = a * a;

        // V in the tangent frame where N = +Z
        const float v[3] = {std::sqrt(1.f - nv * nv), 0.f, nv};

        EnvBrdf sum;
        for (uint32_t i = 0; i < samples; ++i) {
            const float u1       = (static_cast<float>(i) + 0.5f) / static_cast<float>(samples);
            const float u2       = detail::RadicalInverse(i);
            const float phi      = 2.f * kPi * u1;
            const float cosTheta = std::sqrt((1.f - u2) / (1.f + (a2 - 1.f) * u2));
            const float sinTheta = std::sqrt(std::fmax(0.f, 1.f - cosTheta * cosTheta));
            const float h[3]     = {sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta};

            const float vdoth = v[0] * h[0] + v[1] * h[1] + v[2] * h[2];
            const float ndotl = 2.f * vdoth * h[2] - v[2]; // L = reflect(-V, H), its z
            if (!(ndotl > 0.f) || !(vdoth > 0.f)) continue;

            // BRDF * N.L / pdf with pdf = D N.H / (4 V.H): D cancels
            const float ndoth  = h[2];
            const float weight = VisibilitySmithGgx(ndotl, nv, a) * 4.f * ndotl * vdoth / ndoth;
            const float m      = 1.f - vdoth;
            const float fc     = m * m * m * m * m;
            sum.scale += (1.f - fc) * weight;
            sum.bias += fc * weight;
        }
        sum.scale /= static_cast<float>(samples);
        sum.bias /= static_cast<float>(samples);
        return sum;
    }

    /// The BRDF LUT: what the renderer uploads as an RG16_FLOAT texture
    /// (step 3) and samples with a linear clamp sampler.
    struct BrdfLut {
        uint32_t           size = 0;
        std::vector<float> rg; ///< size * size * 2: (scale, bias) per texel; row = roughness, column = N.V.

        /// Bilinear lookup with texel-centre addressing and edge clamping,
        /// exactly as the GPU samples it.
        /// @param ndotv     0-1, across.
        /// @param roughness 0-1, down.
        [[nodiscard]] EnvBrdf Sample(const float ndotv, const float roughness) const {
            if (size == 0 || rg.size() < static_cast<size_t>(size) * size * 2) return {};
            const float fs = static_cast<float>(size);
            auto coord = [fs, this](const float t, int32_t* i0, int32_t* i1, float* f) {
                const float c  = (t < 0.f ? 0.f : (t > 1.f ? 1.f : t)) * fs - 0.5f;
                const float fl = std::floor(c);
                *f             = c - fl;
                const auto last = static_cast<int32_t>(size) - 1;
                *i0 = static_cast<int32_t>(fl) < 0 ? 0 : (static_cast<int32_t>(fl) > last ? last : static_cast<int32_t>(fl));
                *i1 = *i0 + 1 > last ? last : *i0 + 1;
                if (c < 0.f) *f = 0.f;
            };
            int32_t x0, x1, y0, y1;
            float   fx, fy;
            coord(ndotv, &x0, &x1, &fx);
            coord(roughness, &y0, &y1, &fy);
            auto at = [this](const int32_t x, const int32_t y, const int c) {
                return rg[(static_cast<size_t>(y) * size + static_cast<size_t>(x)) * 2 + c];
            };
            EnvBrdf out;
            float*  dst[2] = {&out.scale, &out.bias};
            for (int c = 0; c < 2; ++c) {
                const float top    = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * fx;
                const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * fx;
                *dst[c]            = top + (bottom - top) * fy;
            }
            return out;
        }
    };

    /// Fills the LUT, texel centres: column i is N.V = (i + 0.5) / size, row j
    /// is roughness = (j + 0.5) / size. The renderer calls it once at Init.
    inline BrdfLut GenerateBrdfLut(const uint32_t size = kBrdfLutSize, const uint32_t samples = kBrdfLutSamples) {
        BrdfLut lut;
        lut.size = size;
        lut.rg.resize(static_cast<size_t>(size) * size * 2);
        for (uint32_t y = 0; y < size; ++y)
            for (uint32_t x = 0; x < size; ++x) {
                const float   ndotv     = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
                const float   roughness = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
                const EnvBrdf e         = IntegrateEnvBrdf(ndotv, roughness, samples);
                lut.rg[(static_cast<size_t>(y) * size + x) * 2 + 0] = e.scale;
                lut.rg[(static_cast<size_t>(y) * size + x) * 2 + 1] = e.bias;
            }
        return lut;
    }

    /// The specular share of the environment per channel: `F0 * A + B`,
    /// scaled by the multi-scatter compensation when @p multiScatter is set.
    inline vec3 EnvBrdfFromLut(const vec3& f0, const EnvBrdf& e, const bool multiScatter = true) {
        const float ess  = e.scale + e.bias;
        const float f[3] = {f0.x, f0.y, f0.z};
        float       out[3];
        for (int c = 0; c < 3; ++c) {
            const float single = f[c] * e.scale + e.bias;
            const float comp   = multiScatter && ess > 1e-4f ? 1.f + f[c] * (1.f / ess - 1.f) : 1.f;
            out[c]             = single * comp;
        }
        return {out[0], out[1], out[2]};
    }

    /// Turns a world direction into the environment's own frame: the
    /// environment is turned by @p radians around +Y (right-handed: +X goes
    /// towards -Z), so lookups turn the other way. Used for the cube and the
    /// SH alike, so no SH rotation is needed.
    inline vec3 EnvironmentLookupDir(const vec3& d, const float radians) {
        const float c = std::cos(radians), s = std::sin(radians);
        // Inverse rotation (by -radians) of d
        return {d.x * c - d.z * s, d.y, d.x * s + d.z * c};
    }

    /// The mip of the prefiltered cube for a roughness: the cook stores
    /// roughness m / (mipCount - 1) at mip m.
    inline float EnvironmentLod(const float roughness, const uint32_t mipCount) {
        const float r = roughness < 0.f ? 0.f : (roughness > 1.f ? 1.f : roughness);
        return mipCount > 1 ? r * static_cast<float>(mipCount - 1) : 0.f;
    }

    /// What AmbientLighting needs about one environment map.
    struct IblEnvironment {
        const float* irradianceSh = nullptr; ///< 27 floats (NoxEnvHeader::irradianceSh).
        uint32_t     mipCount     = 1;       ///< Of the prefiltered cube.
        float        intensity    = 1.f;     ///< nox.Environment iblIntensity.
        float        rotation     = 0.f;     ///< Radians around +Y (nox.Environment rotation).
    };

    /// All ambient light reaching the camera from one surface point, lit by
    /// an environment map: the IBL counterpart of AmbientLighting.
    /// @param n, v        Unit length, @p v towards the camera.
    /// @param s           The surface.
    /// @param ao          0-1.
    /// @param env         The environment's SH, mip count, intensity and rotation.
    /// @param prefiltered Callable `vec3(const vec3& dir, float lod)`: the cube
    ///                    sampled at an environment-frame direction (the GPU's
    ///                    SampleLevel; tests pass a function).
    /// @param lut         The BRDF LUT.
    template<typename Prefiltered>
    vec3 AmbientLightingIbl(const vec3& n, const vec3& v, const BrdfSurface& s, const float ao,
                            const IblEnvironment& env, Prefiltered&& prefiltered, const BrdfLut& lut) {
        using namespace detail;
        const float metallic  = Saturate(s.metallic);
        float       roughness = Saturate(s.roughness);
        roughness             = roughness < kMinRoughness ? kMinRoughness : roughness;
        const float ndotv     = std::fmax(Dot(n, v), 1e-4f);
        const float occlusion = Saturate(ao);

        const vec3 f0  = {kDielectricF0 + (s.albedo.x - kDielectricF0) * metallic,
                          kDielectricF0 + (s.albedo.y - kDielectricF0) * metallic,
                          kDielectricF0 + (s.albedo.z - kDielectricF0) * metallic};
        const vec3 brdf = EnvBrdfFromLut(f0, lut.Sample(ndotv, roughness));

        // Diffuse: the SH at the normal (never negative)
        vec3 diff;
        if (env.irradianceSh) {
            const vec3  ln   = EnvironmentLookupDir(n, env.rotation);
            const float d[3] = {ln.x, ln.y, ln.z};
            float       rgb[3];
            NoxEnvEvalSh(env.irradianceSh, d, rgb);
            diff = {std::fmax(rgb[0], 0.f), std::fmax(rgb[1], 0.f), std::fmax(rgb[2], 0.f)};
        }

        // Specular: the prefiltered cube along the dominant reflection direction
        const float nv2  = 2.f * Dot(n, v);
        const vec3  r    = {nv2 * n.x - v.x, nv2 * n.y - v.y, nv2 * n.z - v.z};
        const vec3  dir  = EnvironmentLookupDir(SpecularDominantDir(n, r, roughness), env.rotation);
        const vec3  spec = prefiltered(dir, EnvironmentLod(roughness, env.mipCount));

        const float so = SpecularOcclusion(ndotv, occlusion, roughness);
        const float kd = (1.f - metallic) * occlusion;
        const float k  = env.intensity;
        return {(diff.x * s.albedo.x * kd * (1.f - brdf.x) + spec.x * brdf.x * so) * k,
                (diff.y * s.albedo.y * kd * (1.f - brdf.y) + spec.y * brdf.y * so) * k,
                (diff.z * s.albedo.z * kd * (1.f - brdf.z) + spec.z * brdf.z * so) * k};
    }

} // namespace nox::render