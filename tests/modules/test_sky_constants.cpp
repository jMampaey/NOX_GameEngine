#include <doctest/doctest.h>
#include "sky_constants.hpp"

#include <cmath>
#include <cstddef>

// ── Sky constants (HDR environment maps and sky, step 4) ───────────────────
// The sky pass's constants and decisions (sky_constants.hpp): its layout, the
// direction each pixel looks along (SkyDirection, the shader's maths), and
// when a view draws the sky at all.

using namespace nox::render;

namespace {

// Left-handed perspective, +Z forward, depth 0-1 (as the engine's cameras)
mat4 Perspective(const float fovY, const float aspect, const float nearZ, const float farZ) {
    const float t = std::tan(fovY * 0.5f);
    mat4        m = {};
    m.m[0][0]     = 1.f / (aspect * t);
    m.m[1][1]     = 1.f / t;
    m.m[2][2]     = farZ / (farZ - nearZ);
    m.m[2][3]     = 1.f;
    m.m[3][2]     = -nearZ * farZ / (farZ - nearZ);
    return m;
}

// A camera at `pos` looking along +Z: the view matrix is the inverse translation
mat4 ViewAt(const vec3& pos) { return Math::Translate({-pos.x, -pos.y, -pos.z}); }

SceneLighting SkyLighting() {
    SceneLighting l;
    l.showSky      = true;
    l.skyIntensity = 1.f;
    return l;
}

} // namespace

TEST_SUITE("Sky constants") {

    TEST_CASE("The layout matches the HLSL cbuffer") {
        CHECK(sizeof(SkyConstants) == 80);
        CHECK(offsetof(SkyConstants, rotationCos) == 64);
        CHECK(offsetof(SkyConstants, rotationSin) == 68);
        CHECK(offsetof(SkyConstants, intensity) == 72);
    }

    TEST_CASE("The screen centre looks along the camera's forward axis") {
        const SkyConstants c = MakeSkyConstants(ViewAt({0.f, 0.f, 0.f}), Perspective(1.2f, 1.5f, 0.1f, 500.f),
                                                SkyLighting());
        const vec3 d = SkyDirection(c, 0.f, 0.f);
        CHECK(d.x == doctest::Approx(0.f).epsilon(1e-4));
        CHECK(d.y == doctest::Approx(0.f).epsilon(1e-4));
        CHECK(d.z == doctest::Approx(1.f));
    }

    TEST_CASE("The screen edges look out at half the field of view") {
        const float        fovY = 1.2f, aspect = 1.5f;
        const SkyConstants c    = MakeSkyConstants(ViewAt({0.f, 0.f, 0.f}), Perspective(fovY, aspect, 0.1f, 500.f),
                                                   SkyLighting());
        const vec3 top = SkyDirection(c, 0.f, 1.f);
        CHECK(top.y > 0.f);
        CHECK(std::atan2(top.y, top.z) == doctest::Approx(fovY * 0.5f).epsilon(1e-3));

        const vec3 right = SkyDirection(c, 1.f, 0.f);
        CHECK(right.x > 0.f);
        CHECK(right.x / right.z == doctest::Approx(aspect * std::tan(fovY * 0.5f)).epsilon(1e-3));
    }

    TEST_CASE("Moving the camera doesn't move the sky") {
        const mat4         proj = Perspective(1.f, 1.f, 0.1f, 500.f);
        const SkyConstants home = MakeSkyConstants(ViewAt({0.f, 0.f, 0.f}), proj, SkyLighting());
        const SkyConstants away = MakeSkyConstants(ViewAt({120.f, -30.f, 45.f}), proj, SkyLighting());
        const float xs[] = {-0.8f, 0.f, 0.6f};
        const float ys[] = {-0.5f, 0.3f};
        for (const float x : xs) {
            for (const float y : ys) {
                const vec3 a = SkyDirection(home, x, y);
                const vec3 b = SkyDirection(away, x, y);
                CHECK(a.x == doctest::Approx(b.x).epsilon(1e-4));
                CHECK(a.y == doctest::Approx(b.y).epsilon(1e-4));
                CHECK(a.z == doctest::Approx(b.z).epsilon(1e-4));
            }
        }
    }

    TEST_CASE("Turning the camera turns the sky with it") {
        // Yawed 90 degrees: the camera's forward is +X, so the centre looks along +X
        const mat4         cameraWorld = Math::TRS({0.f, 0.f, 0.f}, {0.f, 90.f, 0.f}, {1.f, 1.f, 1.f});
        const SkyConstants c = MakeSkyConstants(Math::Inverse(cameraWorld), Perspective(1.f, 1.f, 0.1f, 500.f),
                                                SkyLighting());
        const vec3 d = SkyDirection(c, 0.f, 0.f);
        CHECK(std::fabs(d.x) == doctest::Approx(1.f).epsilon(1e-4));
        CHECK(d.z == doctest::Approx(0.f).epsilon(1e-4));
    }

    TEST_CASE("Intensity and rotation come from the scene") {
        SceneLighting l              = SkyLighting();
        l.skyIntensity               = 3.f;
        l.environmentRotation        = 1.5707964f;
        const mat4         proj      = Perspective(1.f, 1.f, 0.1f, 500.f);
        SkyConstants       c         = MakeSkyConstants(ViewAt({}), proj, l);
        CHECK(c.intensity == doctest::Approx(3.f));
        CHECK(c.rotationCos == doctest::Approx(0.f).epsilon(1e-5));
        CHECK(c.rotationSin == doctest::Approx(1.f));

        l.skyIntensity        = -2.f;
        l.environmentRotation = std::nanf("");
        c                     = MakeSkyConstants(ViewAt({}), proj, l);
        CHECK(c.intensity == 0.f);
        CHECK(c.rotationCos == 1.f);
        CHECK(c.rotationSin == 0.f);
    }

    TEST_CASE("The sky draws only when wanted, loaded and in a lit view mode") {
        SceneLighting l = SkyLighting();
        CHECK(ShouldDrawSky(l, true, ViewMode::Lit));
        CHECK(ShouldDrawSky(l, true, ViewMode::LightingOnly));
        CHECK_FALSE(ShouldDrawSky(l, false, ViewMode::Lit));
        CHECK_FALSE(ShouldDrawSky(l, true, ViewMode::Normals));
        CHECK_FALSE(ShouldDrawSky(l, true, ViewMode::ShadowCascades));
        l.showSky = false;
        CHECK_FALSE(ShouldDrawSky(l, true, ViewMode::Lit));
    }
}