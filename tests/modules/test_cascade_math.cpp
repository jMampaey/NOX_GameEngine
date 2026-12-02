#include <doctest/doctest.h>
#include "cascade_math.hpp"
#include "camera_math.hpp"
#include "math.hpp"

#include <cmath>
#include <initializer_list>
#include <limits>

// -- Cascade maths (roadmap: Shadows, step 1) --------------------------------
// Splits, coverage, stability (sphere radius, texel snapping), casters
// outside the view, and cascade selection. No GPU: real CameraMath matrices.

using namespace nox::render;

namespace {
    constexpr float kNear   = 0.1f;
    constexpr float kFar    = 1000.f;
    constexpr float kAspect = 16.f / 9.f;
    constexpr float kFovY   = 60.f;

    // A camera at a position with Euler rotation (degrees), CameraMath's convention
    struct Camera {
        mat4 view;
        mat4 proj;
    };

    Camera MakeCamera(const vec3& position, const vec3& euler = {0.f, 0.f, 0.f}) {
        const mat4 world = Math::TRS(position, euler, {1.f, 1.f, 1.f});
        return {CameraMath::ViewFromWorld(world), CameraMath::Perspective(kAspect, kFovY, kNear, kFar)};
    }

    // A sun coming in at an angle, as in the validation scenes
    const vec3 kSun = {0.4f, -1.f, 0.3f};

    ShadowCascades Build(const Camera& camera, const CascadeSettings& settings = {}, const vec3& sun = kSun) {
        return BuildShadowCascades(camera.view, camera.proj, sun, settings);
    }

    vec3 Transform(const vec3& p, const mat4& m) {
        return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
                p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
                p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
    }

    // The world-space corner of the view frustum at view depth z, on side (sx, sy)
    vec3 CornerAt(const Camera& camera, const float z, const float sx, const float sy) {
        const vec3 viewSpace = {sx * z / camera.proj.m[0][0], sy * z / camera.proj.m[1][1], z};
        return Transform(viewSpace, Math::Inverse(camera.view));
    }

    // Whether a world point is inside a cascade's shadow map (orthographic: w = 1)
    bool InsideCascade(const ShadowCascade& cascade, const vec3& world) {
        const vec3 clip = Transform(world, cascade.viewProj);
        constexpr float eps = 1e-3f;
        return clip.x >= -1.f - eps && clip.x <= 1.f + eps && clip.y >= -1.f - eps && clip.y <= 1.f + eps &&
               clip.z >= -eps && clip.z <= 1.f + eps;
    }

    // How far a value is from the nearest whole multiple of step, in steps
    float OffGrid(const float value, const float step) {
        const float steps = value / step;
        return std::fabs(steps - std::round(steps));
    }

    const vec3 kUnitMin = {-0.5f, -0.5f, -0.5f};
    const vec3 kUnitMax = {0.5f, 0.5f, 0.5f};
}

TEST_SUITE("Cascade maths") {

    TEST_CASE("Splits increase and the last one is the max distance") {
        float far[kMaxShadowCascades] = {};
        ComputeCascadeSplits(0.1f, 60.f, 4, 0.7f, far);
        CHECK(far[0] > 0.1f);
        for (uint32_t i = 1; i < 4; ++i) CHECK(far[i] > far[i - 1]);
        CHECK(far[3] == 60.f);
    }

    TEST_CASE("Lambda 0 splits evenly and lambda 1 logarithmically") {
        float even[3] = {};
        ComputeCascadeSplits(1.f, 100.f, 3, 0.f, even);
        CHECK(even[0] == doctest::Approx(34.f));
        CHECK(even[1] == doctest::Approx(67.f));

        float log[3] = {};
        ComputeCascadeSplits(1.f, 1000.f, 3, 1.f, log);
        CHECK(log[0] == doctest::Approx(10.f));
        CHECK(log[1] == doctest::Approx(100.f));
        CHECK(log[2] == 1000.f);
    }

    TEST_CASE("A camera and a light give valid cascades with the settings' count") {
        const ShadowCascades cascades = Build(MakeCamera({0.f, 2.f, 0.f}));
        CHECK(cascades.valid);
        CHECK(cascades.count == 3);
        CHECK(cascades.cascades[0].splitNear == doctest::Approx(kNear));
        CHECK(cascades.cascades[2].splitFar == doctest::Approx(60.f));
        for (uint32_t i = 1; i < cascades.count; ++i)
            CHECK(cascades.cascades[i].splitNear == cascades.cascades[i - 1].splitFar);
    }

    TEST_CASE("Out-of-range settings are clamped") {
        CascadeSettings settings;
        settings.cascadeCount = 0;
        CHECK(Build(MakeCamera({0.f, 0.f, 0.f}), settings).count == 1);
        settings.cascadeCount = 9;
        CHECK(Build(MakeCamera({0.f, 0.f, 0.f}), settings).count == kMaxShadowCascades);

        // Max distance past the camera's far plane stops at the far plane
        settings.cascadeCount = 2;
        settings.maxDistance  = 5000.f;
        const ShadowCascades far = Build(MakeCamera({0.f, 0.f, 0.f}), settings);
        // The far plane is read back from the float projection (1 - m22 is tiny),
        // so it comes back within about 0.01%
        CHECK(far.cascades[1].splitFar == doctest::Approx(kFar).epsilon(1e-3));
    }

    TEST_CASE("No usable camera or light gives no cascades") {
        const Camera camera = MakeCamera({0.f, 0.f, 0.f});
        CHECK_FALSE(BuildShadowCascades(camera.view, camera.proj, {0.f, 0.f, 0.f}, {}).valid);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        CHECK_FALSE(BuildShadowCascades(camera.view, camera.proj, {nan, -1.f, 0.f}, {}).valid);
        CHECK_FALSE(BuildShadowCascades(camera.view, mat4{}, kSun, {}).valid);
        CHECK_FALSE(BuildShadowCascades(camera.view, Math::Identity(), kSun, {}).valid); // not a perspective

        CascadeSettings settings;
        settings.maxDistance = 0.05f; // before the near plane
        CHECK_FALSE(BuildShadowCascades(camera.view, camera.proj, kSun, settings).valid);

        const ShadowCascades none = BuildShadowCascades(camera.view, mat4{}, kSun, {});
        CHECK(none.count == 0);
        CHECK(CascadeCasterMask(none, kUnitMin, kUnitMax, Math::Identity()) == 0);
        CHECK(SelectCascade(none, 1.f) == -1);
    }

    TEST_CASE("Every cascade covers its whole slice of the view") {
        for (const vec3 euler : {vec3{0.f, 0.f, 0.f}, vec3{-20.f, 35.f, 0.f}, vec3{10.f, 170.f, 5.f}}) {
            const Camera         camera   = MakeCamera({3.f, 1.7f, -8.f}, euler);
            const ShadowCascades cascades = Build(camera);
            REQUIRE(cascades.valid);
            for (uint32_t i = 0; i < cascades.count; ++i) {
                const ShadowCascade& c = cascades.cascades[i];
                for (const float z : {c.splitNear, c.splitFar})
                    for (const float sy : {-1.f, 1.f})
                        for (const float sx : {-1.f, 1.f}) CHECK(InsideCascade(c, CornerAt(camera, z, sx, sy)));
            }
        }
    }

    TEST_CASE("Turning the camera never changes a cascade's size") {
        const ShadowCascades reference = Build(MakeCamera({0.f, 1.7f, 0.f}));
        for (const float yaw : {13.f, 45.f, 90.f, 211.f})
            for (const float pitch : {-40.f, 0.f, 25.f}) {
                const ShadowCascades turned = Build(MakeCamera({0.f, 1.7f, 0.f}, {pitch, yaw, 0.f}));
                for (uint32_t i = 0; i < reference.count; ++i) {
                    CHECK(turned.cascades[i].radius == reference.cascades[i].radius);
                    CHECK(turned.cascades[i].texelSize == reference.cascades[i].texelSize);
                }
            }
    }

    TEST_CASE("Cascade centres sit on whole shadow-map texels") {
        for (const float x : {0.f, 0.013f, 0.27f, 5.5f, -31.7f}) {
            const ShadowCascades cascades = Build(MakeCamera({x, 1.7f, x * 0.5f}, {-10.f, x * 7.f, 0.f}));
            REQUIRE(cascades.valid);
            for (uint32_t i = 0; i < cascades.count; ++i) {
                const ShadowCascade& c     = cascades.cascades[i];
                const vec3           light = Transform(c.center, cascades.lightView);
                CHECK(OffGrid(light.x, c.texelSize) < 1e-2f);
                CHECK(OffGrid(light.y, c.texelSize) < 1e-2f);
            }
        }
    }

    TEST_CASE("A small camera move shifts the shadow map by whole texels or not at all") {
        const ShadowCascades before = Build(MakeCamera({2.f, 1.7f, 4.f}, {-15.f, 30.f, 0.f}));
        const ShadowCascades after  = Build(MakeCamera({2.003f, 1.7f, 4.002f}, {-15.f, 30.f, 0.f}));
        for (uint32_t i = 0; i < before.count; ++i) {
            const vec3  a     = Transform(before.cascades[i].center, before.lightView);
            const vec3  b     = Transform(after.cascades[i].center, after.lightView);
            const float texel = before.cascades[i].texelSize;
            CHECK(OffGrid(b.x - a.x, texel) < 1e-2f);
            CHECK(OffGrid(b.y - a.y, texel) < 1e-2f);
        }
    }

    TEST_CASE("The texel size follows the resolution") {
        CascadeSettings low;
        low.resolution = 1024;
        CascadeSettings high;
        high.resolution = 4096;
        const Camera camera = MakeCamera({0.f, 1.7f, 0.f});
        const ShadowCascades a = Build(camera, low);
        const ShadowCascades b = Build(camera, high);
        CHECK(a.cascades[0].texelSize == doctest::Approx(b.cascades[0].texelSize * 4.f));
        CHECK(a.cascades[0].texelSize == doctest::Approx(2.f * a.cascades[0].radius / 1024.f));
    }

    TEST_CASE("The light view looks along the light, whichever way it points") {
        for (const vec3 dir : {vec3{0.f, -1.f, 0.f}, vec3{0.f, 1.f, 0.f}, kSun, vec3{1.f, 0.f, 0.f}}) {
            const mat4 lightView = LightViewMatrix(dir);
            const vec3 along     = Transform(Math::Normalize(dir), lightView);
            CHECK(along.x == doctest::Approx(0.f).epsilon(1e-4));
            CHECK(along.y == doctest::Approx(0.f).epsilon(1e-4));
            CHECK(along.z == doctest::Approx(1.f));
        }
        CHECK(LightViewMatrix({0.f, 0.f, 0.f}) == Math::Identity());
    }

    TEST_CASE("A caster outside the view but between it and the sun is kept") {
        // Camera looking down -Z from 1.7 m, sun straight down
        const Camera         camera   = MakeCamera({0.f, 1.7f, 0.f});
        const ShadowCascades cascades = Build(camera, {}, {0.f, -1.f, 0.f});
        REQUIRE(cascades.valid);

        // A box 40 m up, above a point 5 m ahead: out of the view, but its
        // shadow falls into the first cascade
        const mat4 overhead = Math::TRS({0.f, 40.f, -5.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        CHECK((CascadeCasterMask(cascades, kUnitMin, kUnitMax, overhead) & 1u) != 0);

        // Far off to the side: no cascade
        const mat4 aside = Math::TRS({400.f, 0.f, -5.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        CHECK(CascadeCasterMask(cascades, kUnitMin, kUnitMax, aside) == 0);

        // Deep below the ground, past every cascade's far side: it can't shadow anything
        const mat4 below = Math::TRS({0.f, -200.f, -5.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        CHECK(CascadeCasterMask(cascades, kUnitMin, kUnitMax, below) == 0);
    }

    TEST_CASE("Each depth reads the cascade whose slice holds it") {
        const ShadowCascades cascades = Build(MakeCamera({0.f, 1.7f, 0.f}));
        REQUIRE(cascades.valid);
        CHECK(SelectCascade(cascades, kNear) == 0);
        for (uint32_t i = 0; i < cascades.count; ++i) {
            const ShadowCascade& c = cascades.cascades[i];
            CHECK(SelectCascade(cascades, (c.splitNear + c.splitFar) * 0.5f) == static_cast<int>(i));
            CHECK(SelectCascade(cascades, c.splitFar) == static_cast<int>(i));
        }
        CHECK(SelectCascade(cascades, 60.5f) == -1);
        CHECK(SelectCascade(cascades, std::numeric_limits<float>::quiet_NaN()) == -1);
    }

    TEST_CASE("Cascades blend into the next one only in their last tenth") {
        const ShadowCascades cascades = Build(MakeCamera({0.f, 1.7f, 0.f}));
        REQUIRE(cascades.valid);
        const ShadowCascade& first = cascades.cascades[0];
        const float          range = first.splitFar - first.splitNear;

        CHECK(CascadeBlendWeight(cascades, 0, first.splitNear + range * 0.5f) == 0.f);
        CHECK(CascadeBlendWeight(cascades, 0, first.splitFar - range * kCascadeBlendBand) == doctest::Approx(0.f));
        CHECK(CascadeBlendWeight(cascades, 0, first.splitFar - range * kCascadeBlendBand * 0.5f) ==
              doctest::Approx(0.5f));
        CHECK(CascadeBlendWeight(cascades, 0, first.splitFar) == doctest::Approx(1.f));

        // The last cascade never blends into a next one
        const int last = static_cast<int>(cascades.count) - 1;
        CHECK(CascadeBlendWeight(cascades, last, cascades.cascades[last].splitFar) == 0.f);
        CHECK(CascadeBlendWeight(cascades, -1, 1.f) == 0.f);
    }

    TEST_CASE("Shadows fade out at the end of the last cascade") {
        const ShadowCascades cascades = Build(MakeCamera({0.f, 1.7f, 0.f}));
        REQUIRE(cascades.valid);
        const ShadowCascade& last = cascades.cascades[cascades.count - 1];
        CHECK(ShadowFadeOut(cascades, 1.f) == 1.f);
        CHECK(ShadowFadeOut(cascades, last.splitNear) == 1.f);
        CHECK(ShadowFadeOut(cascades, last.splitFar) == doctest::Approx(0.f));
        CHECK(ShadowFadeOut(cascades, last.splitFar + 10.f) == 0.f);
    }
}