#include <doctest/doctest.h>
#include "ibl_math.hpp"

#include <cmath>
#include <vector>

// ── IBL math (HDR environment maps and sky, step 2) ────────────────────────
// The CPU copy of the environment-map branch of AmbientLighting
// (ibl_math.hpp): the BRDF LUT, multi-scatter compensation, the lookup
// direction and mip, and the whole ambient term in a white furnace.
// The hemisphere path (lighting_math.hpp) is not touched; its tests stay as
// they are.

using namespace nox::render;

namespace {

// A small LUT shared by the tests: accurate enough, and fast in Debug
const BrdfLut& SmallLut() {
    static const BrdfLut lut = GenerateBrdfLut(32, 256);
    return lut;
}

// SH9 of a uniform environment of radiance `value` (only band 0)
std::vector<float> UniformSh(const float value) {
    std::vector<float> sh(NOX_ENV_SH_FLOATS, 0.f);
    sh[0] = sh[1] = sh[2] = value / 0.282095f;
    return sh;
}

vec3 FromAngle(const float ndotv) { return {std::sqrt(1.f - ndotv * ndotv), 0.f, ndotv}; }

} // namespace

TEST_SUITE("IBL math - BRDF LUT") {

    TEST_CASE("The integrated environment BRDF matches brute-force references") {
        // Ess = A + B, the directional albedo of single-scattering GGX with
        // height-correlated Smith, checked against a uniform-sampling
        // reference (400k samples)
        struct Ref { float ndotv, roughness, ess; };
        const Ref refs[] = {{1.f, 1.f, 0.3065f}, {0.5f, 1.f, 0.4501f}, {0.5f, 0.5f, 0.8507f}, {1.f, 0.5f, 0.9165f}};
        for (const Ref& ref : refs) {
            CAPTURE(ref.ndotv);
            CAPTURE(ref.roughness);
            const EnvBrdf e = IntegrateEnvBrdf(ref.ndotv, ref.roughness, 1024);
            CHECK(e.scale + e.bias == doctest::Approx(ref.ess).epsilon(0.01));
        }
    }

    TEST_CASE("Smooth and head-on reflects everything with no Fresnel bias") {
        const EnvBrdf e = IntegrateEnvBrdf(1.f, 0.f, 256);
        CHECK(e.scale == doctest::Approx(1.f).epsilon(0.01));
        CHECK(e.bias == doctest::Approx(0.f).epsilon(0.01));

        // Grazing: Fresnel takes over, the bias grows
        const EnvBrdf grazing = IntegrateEnvBrdf(0.05f, 0.f, 256);
        CHECK(grazing.bias > 0.5f);
    }

    TEST_CASE("Rougher surfaces lose more energy to single scattering") {
        float previous = 2.f;
        for (const float r : {0.1f, 0.3f, 0.5f, 0.7f, 1.f}) {
            const EnvBrdf e   = IntegrateEnvBrdf(1.f, r, 512);
            const float   ess = e.scale + e.bias;
            CHECK(ess <= 1.001f);
            CHECK(ess < previous);
            previous = ess;
        }
    }

    TEST_CASE("Every LUT texel holds the integral at its centre") {
        const BrdfLut lut = GenerateBrdfLut(8, 64);
        REQUIRE(lut.size == 8);
        REQUIRE(lut.rg.size() == 8 * 8 * 2);
        const EnvBrdf e = IntegrateEnvBrdf(5.5f / 8.f, 2.5f / 8.f, 64); // column 5, row 2
        CHECK(lut.rg[(2 * 8 + 5) * 2 + 0] == doctest::Approx(e.scale));
        CHECK(lut.rg[(2 * 8 + 5) * 2 + 1] == doctest::Approx(e.bias));
    }

    TEST_CASE("Sampling is bilinear between texel centres and clamps at the edges") {
        const BrdfLut& lut = SmallLut();
        // At a texel centre: that texel
        const EnvBrdf centre = lut.Sample(10.5f / 32.f, 20.5f / 32.f);
        CHECK(centre.scale == doctest::Approx(lut.rg[(20 * 32 + 10) * 2]));
        // Half way between two centres: their average
        const EnvBrdf half = lut.Sample(11.f / 32.f, 20.5f / 32.f);
        CHECK(half.scale == doctest::Approx(0.5f * (lut.rg[(20 * 32 + 10) * 2] + lut.rg[(20 * 32 + 11) * 2])));
        // Outside: the edge texel
        const EnvBrdf below = lut.Sample(-1.f, 0.f);
        CHECK(below.scale == doctest::Approx(lut.rg[0]));
        const EnvBrdf above = lut.Sample(2.f, 2.f);
        CHECK(above.bias == doctest::Approx(lut.rg[(31 * 32 + 31) * 2 + 1]));
        // An empty LUT gives zeros instead of reading out of bounds
        CHECK(BrdfLut{}.Sample(0.5f, 0.5f).scale == 0.f);
    }

    TEST_CASE("Sampled values stay close to the exact integral") {
        const BrdfLut& lut = SmallLut();
        for (const float r : {0.2f, 0.5f, 0.9f})
            for (const float nv : {0.3f, 0.6f, 0.9f}) {
                CAPTURE(r);
                CAPTURE(nv);
                const EnvBrdf exact   = IntegrateEnvBrdf(nv, r, 1024);
                const EnvBrdf sampled = lut.Sample(nv, r);
                CHECK(sampled.scale == doctest::Approx(exact.scale).epsilon(0.03));
                CHECK(sampled.bias == doctest::Approx(exact.bias).epsilon(0.03).scale(1.f));
            }
    }
}

TEST_SUITE("IBL math - multi-scatter") {

    TEST_CASE("Compensation makes a white metal reflect exactly 1") {
        for (const float r : {0.1f, 0.5f, 1.f}) {
            CAPTURE(r);
            const EnvBrdf e   = IntegrateEnvBrdf(0.8f, r, 512);
            const vec3    one = EnvBrdfFromLut({1.f, 1.f, 1.f}, e);
            CHECK(one.x == doctest::Approx(1.f).epsilon(1e-4));
        }
    }

    TEST_CASE("Without compensation rough metals are clearly too dark") {
        const EnvBrdf e     = IntegrateEnvBrdf(1.f, 1.f, 512);
        const vec3    plain = EnvBrdfFromLut({1.f, 1.f, 1.f}, e, false);
        CHECK(plain.x < 0.4f);
    }

    TEST_CASE("Dielectrics barely change") {
        const EnvBrdf e     = IntegrateEnvBrdf(0.7f, 0.6f, 512);
        const vec3    plain = EnvBrdfFromLut({0.04f, 0.04f, 0.04f}, e, false);
        const vec3    comp  = EnvBrdfFromLut({0.04f, 0.04f, 0.04f}, e, true);
        CHECK(comp.x >= plain.x);
        CHECK(comp.x - plain.x < 0.01f);
    }
}

TEST_SUITE("IBL math - lookups") {

    TEST_CASE("Mip follows roughness the way the cook stored it") {
        CHECK(EnvironmentLod(0.f, 7) == 0.f);
        CHECK(EnvironmentLod(0.5f, 7) == doctest::Approx(3.f));
        CHECK(EnvironmentLod(1.f, 7) == doctest::Approx(6.f));
        CHECK(EnvironmentLod(2.f, 7) == doctest::Approx(6.f)); // clamped
        CHECK(EnvironmentLod(0.7f, 1) == 0.f);                  // a single mip
    }

    TEST_CASE("Rotation turns the environment around +Y, +X towards -Z") {
        constexpr float kQuarter = 1.57079632679f;
        // Turned a quarter: what was at +X is now at -Z, so looking at -Z
        // reads the environment's own +X
        const vec3 d = EnvironmentLookupDir({0.f, 0.f, -1.f}, kQuarter);
        CHECK(d.x == doctest::Approx(1.f));
        CHECK(d.z == doctest::Approx(0.f).scale(1.f));
        // Up stays up, no rotation is the identity
        const vec3 up = EnvironmentLookupDir({0.f, 1.f, 0.f}, 1.f);
        CHECK(up.y == doctest::Approx(1.f));
        const vec3 same = EnvironmentLookupDir({0.3f, 0.4f, 0.5f}, 0.f);
        CHECK(same.x == doctest::Approx(0.3f));
        CHECK(same.z == doctest::Approx(0.5f));
    }
}

TEST_SUITE("IBL math - ambient lighting") {

    TEST_CASE("White furnace: white metal and white dielectric reflect 1 at every roughness") {
        const std::vector<float> sh = UniformSh(1.f);
        IblEnvironment           env;
        env.irradianceSh = sh.data();
        env.mipCount     = 7;
        auto white       = [](const vec3&, float) { return vec3{1.f, 1.f, 1.f}; };

        for (const float metallic : {0.f, 1.f})
            for (const float r : {0.f, 0.25f, 0.5f, 0.75f, 1.f})
                for (const float nv : {1.f, 0.7f, 0.3f}) {
                    CAPTURE(metallic);
                    CAPTURE(r);
                    CAPTURE(nv);
                    BrdfSurface s;
                    s.metallic  = metallic;
                    s.roughness = r;
                    const vec3 out = AmbientLightingIbl({0.f, 0.f, 1.f}, FromAngle(nv), s, 1.f, env, white, SmallLut());
                    CHECK(out.x == doctest::Approx(1.f).epsilon(0.002));
                    CHECK(out.z == doctest::Approx(1.f).epsilon(0.002));
                }
    }

    TEST_CASE("The cube is read along the dominant direction at the roughness' mip") {
        const std::vector<float> sh = UniformSh(0.f);
        IblEnvironment           env;
        env.irradianceSh = sh.data();
        env.mipCount     = 5;

        vec3  seenDir;
        float seenLod = -1.f;
        auto  record  = [&](const vec3& d, const float lod) {
            seenDir = d;
            seenLod = lod;
            return vec3{};
        };
        BrdfSurface s;
        s.roughness = 0.5f;
        const vec3 n = {0.f, 1.f, 0.f}, v = {0.f, 0.6f, 0.8f};
        AmbientLightingIbl(n, v, s, 1.f, env, record, SmallLut());

        CHECK(seenLod == doctest::Approx(2.f));
        const vec3 r        = {0.f, 0.6f, -0.8f}; // reflect(-v, n)
        const vec3 expected = SpecularDominantDir(n, r, 0.5f);
        CHECK(seenDir.y == doctest::Approx(expected.y));
        CHECK(seenDir.z == doctest::Approx(expected.z));
    }

    TEST_CASE("Diffuse comes from the SH at the turned normal and never goes negative") {
        // SH linear in x: bright towards +X, "negative" towards -X
        std::vector<float> sh(NOX_ENV_SH_FLOATS, 0.f);
        sh[0] = sh[1] = sh[2] = 0.5f / 0.282095f;
        sh[9] = sh[10] = sh[11] = 2.f / 0.488603f; // Y11 (x)
        IblEnvironment env;
        env.irradianceSh = sh.data();
        auto black       = [](const vec3&, float) { return vec3{}; };

        BrdfSurface rough;
        rough.roughness = 1.f;
        const vec3 towardX = AmbientLightingIbl({1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, rough, 1.f, env, black, SmallLut());
        const vec3 awayX   = AmbientLightingIbl({-1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, rough, 1.f, env, black, SmallLut());
        CHECK(towardX.x > 1.f);
        CHECK(awayX.x == 0.f); // 0.5 - 2 clamps to 0

        // Turned a quarter: the bright side now faces -Z
        env.rotation       = 1.57079632679f;
        const vec3 towardZ = AmbientLightingIbl({0.f, 0.f, -1.f}, {0.f, 0.f, -1.f}, rough, 1.f, env, black, SmallLut());
        CHECK(towardZ.x == doctest::Approx(towardX.x).epsilon(1e-3));
    }

    TEST_CASE("Occlusion removes diffuse and intensity scales everything") {
        const std::vector<float> sh = UniformSh(1.f);
        IblEnvironment           env;
        env.irradianceSh = sh.data();
        env.mipCount     = 7;
        auto white       = [](const vec3&, float) { return vec3{1.f, 1.f, 1.f}; };

        BrdfSurface s; // white dielectric, roughness 0.5
        const vec3  n = {0.f, 0.f, 1.f}, v = FromAngle(0.8f);
        const vec3  lit      = AmbientLightingIbl(n, v, s, 1.f, env, white, SmallLut());
        const vec3  occluded = AmbientLightingIbl(n, v, s, 0.f, env, white, SmallLut());
        CHECK(occluded.x < 0.1f); // only what SpecularOcclusion lets through, at most the specular share
        CHECK(occluded.x < lit.x);

        env.intensity      = 2.5f;
        const vec3 doubled = AmbientLightingIbl(n, v, s, 1.f, env, white, SmallLut());
        CHECK(doubled.x == doctest::Approx(lit.x * 2.5f));
    }

    TEST_CASE("Without SH there is no diffuse, only the cube") {
        IblEnvironment env; // irradianceSh = nullptr
        env.mipCount = 7;
        auto white   = [](const vec3&, float) { return vec3{1.f, 1.f, 1.f}; };
        BrdfSurface s;
        s.metallic     = 1.f;
        const vec3 out = AmbientLightingIbl({0.f, 0.f, 1.f}, FromAngle(0.9f), s, 1.f, env, white, SmallLut());
        CHECK(out.x == doctest::Approx(1.f).epsilon(0.002)); // a metal has no diffuse anyway

        s.metallic        = 0.f;
        const vec3 plastic = AmbientLightingIbl({0.f, 0.f, 1.f}, FromAngle(0.9f), s, 1.f, env, white, SmallLut());
        CHECK(plastic.x < 0.1f); // just the specular share
    }
}