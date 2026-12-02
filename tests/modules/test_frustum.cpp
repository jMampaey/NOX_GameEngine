#include <doctest/doctest.h>
#include "frustum.hpp"
#include "light_culling.hpp"
#include "camera_math.hpp"
#include "math.hpp"

#include <cmath>
#include <limits>

// -- Frustum (roadmap: Frustum culling, step 1) -----------------------------
// Plane extraction, spheres, and mesh bounds under a world matrix. No GPU:
// real CameraMath matrices.

using nox::render::Frustum;

namespace {
    // A camera at the origin looking down -Z (CameraMath's convention), 90
    // degrees vertical field of view, square, near 0.1, far 100. At 10 m
    // ahead the view reaches 10 m to either side, up and down.
    Frustum CameraFrustum() {
        const mat4 world = Math::TRS({0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        return Frustum::FromViewProj(
            Math::MatMul(CameraMath::ViewFromWorld(world), CameraMath::Perspective(1.f, 90.f, 0.1f, 100.f)));
    }

    const vec3 kUnitMin = {-0.5f, -0.5f, -0.5f};
    const vec3 kUnitMax = {0.5f, 0.5f, 0.5f};

    mat4 At(const vec3& position, const vec3& euler = {0.f, 0.f, 0.f}, const vec3& scale = {1.f, 1.f, 1.f}) {
        return Math::TRS(position, euler, scale);
    }
}

TEST_SUITE("Frustum") {

    TEST_CASE("A camera matrix gives six valid unit-length planes") {
        const Frustum frustum = CameraFrustum();
        for (int i = 0; i < Frustum::PlaneCount; ++i) {
            const auto& plane = frustum.Planes()[i];
            CHECK(plane.valid);
            const float length = std::sqrt(plane.normal.x * plane.normal.x + plane.normal.y * plane.normal.y +
                                           plane.normal.z * plane.normal.z);
            CHECK(length == doctest::Approx(1.f));
        }
        // The near plane faces down the view direction (-Z)
        CHECK(frustum.Planes()[Frustum::Near].normal.z == doctest::Approx(-1.f));
    }

    TEST_CASE("A default frustum and a zero matrix cull nothing") {
        const Frustum none;
        CHECK(none.IntersectsSphere({0.f, 0.f, 1000.f}, 1.f));
        CHECK(none.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 0.f, 1000.f})));

        const Frustum zero = Frustum::FromViewProj(mat4{});
        for (int i = 0; i < Frustum::PlaneCount; ++i) CHECK_FALSE(zero.Planes()[i].valid);
        CHECK(zero.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 0.f, 1000.f})));
    }

    TEST_CASE("Spheres match the light culling test") {
        const Frustum frustum = CameraFrustum();
        CHECK(frustum.IntersectsSphere({0.f, 0.f, -10.f}, 1.f));
        CHECK_FALSE(frustum.IntersectsSphere({0.f, 0.f, 10.f}, 1.f));
        CHECK_FALSE(frustum.IntersectsSphere({12.f, 0.f, -10.f}, 0.5f));
        CHECK(frustum.IntersectsSphere({12.f, 0.f, -10.f}, 5.f));
    }

    TEST_CASE("A box in front is inside and one behind the camera is outside") {
        const Frustum frustum = CameraFrustum();
        CHECK(frustum.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 0.f, -10.f})));
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 0.f, 10.f})));
    }

    TEST_CASE("Boxes beside, above, below or past the far plane are outside") {
        const Frustum frustum = CameraFrustum();
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({20.f, 0.f, -10.f})));
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({-20.f, 0.f, -10.f})));
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 20.f, -10.f})));
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({0.f, -20.f, -10.f})));
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({0.f, 0.f, -150.f})));
    }

    TEST_CASE("A box across an edge or around the camera is inside") {
        const Frustum frustum = CameraFrustum();
        // Centre outside the right edge (x = 10 at 10 m depth), but it reaches in
        CHECK(frustum.IntersectsBox({-2.f, -0.5f, -0.5f}, {2.f, 0.5f, 0.5f}, At({11.f, 0.f, -10.f})));
        // A big room the camera stands in
        CHECK(frustum.IntersectsBox({-50.f, -50.f, -50.f}, {50.f, 50.f, 50.f}, At({0.f, 0.f, 0.f})));
    }

    TEST_CASE("Scale stretches the box into the view") {
        const Frustum frustum = CameraFrustum();
        // 2 m outside the right edge: a unit box misses, scaled 10x along X it reaches in
        CHECK_FALSE(frustum.IntersectsBox(kUnitMin, kUnitMax, At({12.f, 0.f, -10.f})));
        CHECK(frustum.IntersectsBox(kUnitMin, kUnitMax, At({12.f, 0.f, -10.f}, {0.f, 0.f, 0.f}, {10.f, 1.f, 1.f})));
    }

    TEST_CASE("Rotation turns a long box into or out of the view") {
        const Frustum frustum = CameraFrustum();
        // A 30 m pole along X, 20 m up (the top edge is at 10 m at this depth)
        const vec3 poleMin = {-15.f, -0.1f, -0.1f};
        const vec3 poleMax = {15.f, 0.1f, 0.1f};
        CHECK_FALSE(frustum.IntersectsBox(poleMin, poleMax, At({0.f, 20.f, -10.f})));
        // Turned 90 degrees about Z it points down, from 35 m to 5 m: into the view
        CHECK(frustum.IntersectsBox(poleMin, poleMax, At({0.f, 20.f, -10.f}, {0.f, 0.f, 90.f})));
    }

    TEST_CASE("Off-centre bounds use the bounds' own centre") {
        const Frustum frustum = CameraFrustum();
        // A mesh whose geometry sits 30 m to the side of its pivot
        CHECK_FALSE(frustum.IntersectsBox({29.5f, -0.5f, -0.5f}, {30.5f, 0.5f, 0.5f}, At({0.f, 0.f, -10.f})));
        // The same mesh moved so its geometry is in front of the camera
        CHECK(frustum.IntersectsBox({29.5f, -0.5f, -0.5f}, {30.5f, 0.5f, 0.5f}, At({-30.f, 0.f, -10.f})));
    }

    TEST_CASE("Inverted bounds act as their absolute size") {
        const Frustum frustum = CameraFrustum();
        CHECK(frustum.IntersectsBox(kUnitMax, kUnitMin, At({0.f, 0.f, -10.f})));
        CHECK(frustum.IntersectsBox({2.f, 0.5f, 0.5f}, {-2.f, -0.5f, -0.5f}, At({11.f, 0.f, -10.f})));
    }

    TEST_CASE("Non-finite input is never culled") {
        const Frustum frustum = CameraFrustum();
        const float   nan     = std::numeric_limits<float>::quiet_NaN();
        const float   inf     = std::numeric_limits<float>::infinity();
        mat4          broken  = At({0.f, 0.f, 10.f}); // behind the camera
        broken.m[0][0]        = nan;
        CHECK(frustum.IntersectsBox(kUnitMin, kUnitMax, broken));
        CHECK(frustum.IntersectsBox({nan, 0.f, 0.f}, kUnitMax, At({0.f, 0.f, 10.f})));
        CHECK(frustum.IntersectsSphere({0.f, 0.f, 10.f}, inf));
    }

    TEST_CASE("A flat box, such as a ground plane, is tested by its area") {
        const Frustum frustum = CameraFrustum();
        // A 200 m ground plane 1 m below the camera, with no thickness
        CHECK(frustum.IntersectsBox({-100.f, 0.f, -100.f}, {100.f, 0.f, 100.f}, At({0.f, -1.f, 0.f})));
        // The same plane far below the view
        CHECK_FALSE(frustum.IntersectsBox({-1.f, 0.f, -1.f}, {1.f, 0.f, 1.f}, At({0.f, -50.f, -10.f})));
    }
}