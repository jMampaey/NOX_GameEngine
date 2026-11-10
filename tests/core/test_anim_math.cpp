#include <doctest/doctest.h>
#include "anim_math.hpp"

// ── Animation math (Skeletal animation, step 1) ───────────────────────────
// Quaternions and translation / rotation / scale, as used by the cooker's
// resampling and the runtime's pose sampling.

namespace {
    bool NearlyEqual(const mat4& a, const mat4& b, const float epsilon = 1e-5f) {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (std::fabs(a.m[r][c] - b.m[r][c]) > epsilon) return false;
        return true;
    }

    // Rotation of `degrees` about a unit axis
    vec4 AxisAngle(const vec3& axis, const float degrees) {
        const float half = degrees * Math::TO_RAD * 0.5f;
        return {axis.x * sinf(half), axis.y * sinf(half), axis.z * sinf(half), cosf(half)};
    }
}

TEST_SUITE("Animation math") {

    TEST_CASE("ComposeTRS agrees with Math::TRS") {
        // 90 degrees about Z: TRS's Euler angles and a quaternion must give the same matrix
        const mat4 euler = Math::TRS({1.f, 2.f, 3.f}, {0.f, 0.f, 90.f}, {2.f, 3.f, 4.f});
        const mat4 quat  = Math::ComposeTRS({1.f, 2.f, 3.f}, AxisAngle({0.f, 0.f, 1.f}, 90.f), {2.f, 3.f, 4.f});
        CHECK(NearlyEqual(euler, quat));

        const mat4 euler2 = Math::TRS({0.f, 0.f, 0.f}, {30.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        const mat4 quat2  = Math::ComposeTRS({0.f, 0.f, 0.f}, AxisAngle({1.f, 0.f, 0.f}, 30.f), {1.f, 1.f, 1.f});
        CHECK(NearlyEqual(euler2, quat2));
    }

    TEST_CASE("DecomposeTRSQuat inverts ComposeTRS") {
        const vec4 q = Math::QuatNormalize({0.3f, -0.5f, 0.2f, 0.8f});
        const mat4 m = Math::ComposeTRS({4.f, -1.f, 0.5f}, q, {1.5f, 0.5f, 2.f});
        vec3 t, s;
        vec4 r;
        Math::DecomposeTRSQuat(m, &t, &r, &s);
        CHECK(t.x == doctest::Approx(4.f));
        CHECK(s.y == doctest::Approx(0.5f));
        CHECK(NearlyEqual(Math::ComposeTRS(t, r, s), m));
    }

    TEST_CASE("A mirrored matrix decomposes into a proper rotation and a negative X scale") {
        const mat4 m = Math::MatMul(Math::Scale({-1.f, 1.f, 1.f}), Math::ComposeTRS({}, AxisAngle({0.f, 1.f, 0.f}, 40.f), {1.f, 1.f, 1.f}));
        vec3 t, s;
        vec4 r;
        Math::DecomposeTRSQuat(m, &t, &r, &s);
        CHECK(s.x == doctest::Approx(-1.f));
        CHECK(Math::LengthSquared(r) == doctest::Approx(1.f));
        CHECK(NearlyEqual(Math::ComposeTRS(t, r, s), m));
    }

    TEST_CASE("Nlerp and Slerp take the shorter arc") {
        const vec4 identity = Math::QuatIdentity();
        const vec4 flipped  = {0.f, 0.f, 0.f, -1.f}; // the same rotation
        const vec4 n = Math::QuatNlerp(identity, flipped, 0.5f);
        CHECK(std::fabs(n.w) == doctest::Approx(1.f)); // not a zero (or 180-degree) quaternion

        const vec4 a = AxisAngle({0.f, 1.f, 0.f}, 10.f);
        const vec4 b = -AxisAngle({0.f, 1.f, 0.f}, 30.f); // stored with the opposite sign
        const vec4 s = Math::QuatSlerp(a, b, 0.5f);
        const vec4 expected = AxisAngle({0.f, 1.f, 0.f}, 20.f);
        CHECK(std::fabs(Math::Dot(s, expected)) == doctest::Approx(1.f));
    }

    TEST_CASE("Slerp moves at constant angular speed, Nlerp is close for small steps") {
        const vec4 a = Math::QuatIdentity();
        const vec4 b = AxisAngle({0.f, 1.f, 0.f}, 90.f);
        const vec4 quarter = Math::QuatSlerp(a, b, 0.25f);
        CHECK(std::fabs(Math::Dot(quarter, AxisAngle({0.f, 1.f, 0.f}, 22.5f))) == doctest::Approx(1.f));

        const vec4 c = AxisAngle({0.f, 1.f, 0.f}, 12.f); // one frame of a fast turn
        CHECK(std::fabs(Math::Dot(Math::QuatNlerp(a, c, 0.5f), Math::QuatSlerp(a, c, 0.5f))) == doctest::Approx(1.f).epsilon(1e-5));
    }

    TEST_CASE("QuatNormalize turns a zero quaternion into the identity") {
        const vec4 q = Math::QuatNormalize({0.f, 0.f, 0.f, 0.f});
        CHECK(q.w == 1.f);
        CHECK(q.x == 0.f);
    }

    TEST_CASE("TransformPoint applies a row-vector matrix") {
        const vec3 p = Math::TransformPoint({1.f, 0.f, 0.f}, Math::ComposeTRS({0.f, 5.f, 0.f}, AxisAngle({0.f, 0.f, 1.f}, 90.f), {2.f, 2.f, 2.f}));
        CHECK(p.x == doctest::Approx(0.f).epsilon(1e-5));
        CHECK(p.y == doctest::Approx(7.f)); // +X turned to +Y, scaled by 2, moved up 5
    }
}