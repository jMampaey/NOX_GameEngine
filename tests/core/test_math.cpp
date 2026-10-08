#include <doctest/doctest.h>
#include "math.hpp"
#include "camera_math.hpp"
#include <cmath>

static constexpr auto EPSILON = 1e-4f;

static bool Near(const float a, const float b) { return fabsf(a - b) < EPSILON; }
static bool Near(const vec2& a, const vec2& b) { return Near(a.x, b.x) && Near(a.y, b.y); }
static bool Near(const vec3& a, const vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

static bool Near(const vec4& a, const vec4& b) {
    return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z) && Near(a.w, b.w);
}

static bool Near(const mat4& a, const mat4& b) {
    for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) if (!Near(a.m[r][c], b.m[r][c])) return false;
    return true;
}

// ── Scalar utilities ───────────────────────────────────────────────────────
TEST_SUITE("Math::Scalar") {
    TEST_CASE("Clamp clamps below min") { CHECK(Near(Math::Clamp(-1.f, 0.f, 1.f), 0.f)); }
    TEST_CASE("Clamp clamps above max") { CHECK(Near(Math::Clamp(2.f, 0.f, 1.f), 1.f)); }
    TEST_CASE("Clamp passes through in range") { CHECK(Near(Math::Clamp(0.5f, 0.f, 1.f), 0.5f)); }

    TEST_CASE("Saturate clamps to 0-1") {
        CHECK(Near(Math::Saturate(-1.f), 0.f));
        CHECK(Near(Math::Saturate(2.f), 1.f));
        CHECK(Near(Math::Saturate(0.5f), 0.5f));
    }

    TEST_CASE("Lerp at t=0 returns a") { CHECK(Near(Math::Lerp(0.f, 10.f, 0.f), 0.f)); }
    TEST_CASE("Lerp at t=1 returns b") { CHECK(Near(Math::Lerp(0.f, 10.f, 1.f), 10.f)); }
    TEST_CASE("Lerp at t=0.5 returns midpoint") { CHECK(Near(Math::Lerp(0.f, 10.f, 0.5f), 5.f)); }
}

// ── vec2 ───────────────────────────────────────────────────────────────────
TEST_SUITE("Math::vec2") {
    TEST_CASE("Operator +") { CHECK(Near(vec2(1.f, 2.f) + vec2(3.f, 4.f), vec2(4.f, 6.f))); }
    TEST_CASE("Operator -") { CHECK(Near(vec2(3.f, 4.f) - vec2(1.f, 2.f), vec2(2.f, 2.f))); }
    TEST_CASE("Operator * scalar") { CHECK(Near(vec2(1.f, 2.f) * 2.f, vec2(2.f, 4.f))); }
    TEST_CASE("Operator * scalar commutative") { CHECK(Near(2.f * vec2(1.f, 2.f), vec2(2.f, 4.f))); }
    TEST_CASE("Operator / scalar") { CHECK(Near(vec2(2.f, 4.f) / 2.f, vec2(1.f, 2.f))); }

    TEST_CASE("uv aliases match xy") {
        const vec2 v(3.f, 4.f);
        CHECK(Near(v.u, v.x));
        CHECK(Near(v.v, v.y));
    }

    TEST_CASE("Dot of perpendicular vectors is zero") { CHECK(Near(Math::Dot(vec2(1.f, 0.f), vec2(0.f, 1.f)), 0.f)); }

    TEST_CASE("Length of 3-4 vector is 5") { CHECK(Near(Math::Length(vec2(3.f, 4.f)), 5.f)); }
    TEST_CASE("LengthSquared avoids sqrt") { CHECK(Near(Math::LengthSquared(vec2(3.f, 4.f)), 25.f)); }

    TEST_CASE("Normalize produces unit length") { CHECK(Near(Math::Length(Math::Normalize(vec2(3.f, 4.f))), 1.f)); }

    TEST_CASE("Normalize of zero returns zero") { CHECK(Near(Math::Normalize(vec2(0.f, 0.f)), vec2(0.f, 0.f))); }

    TEST_CASE("Lerp at midpoint") { CHECK(Near(Math::Lerp(vec2(0.f, 0.f), vec2(2.f, 4.f), 0.5f), vec2(1.f, 2.f))); }
    TEST_CASE("Saturate clamps") { CHECK(Near(Math::Saturate(vec2(-1.f, 2.f)), vec2(0.f, 1.f))); }
}

// ── vec3 ───────────────────────────────────────────────────────────────────
TEST_SUITE("Math::vec3") {
    TEST_CASE("Operator +") { CHECK(Near(vec3(1.f, 2.f, 3.f) + vec3(4.f, 5.f, 6.f), vec3(5.f, 7.f, 9.f))); }
    TEST_CASE("Operator -") { CHECK(Near(vec3(4.f, 5.f, 6.f) - vec3(1.f, 2.f, 3.f), vec3(3.f, 3.f, 3.f))); }
    TEST_CASE("Operator * scalar") { CHECK(Near(vec3(1.f, 2.f, 3.f) * 2.f, vec3(2.f, 4.f, 6.f))); }
    TEST_CASE("Operator * scalar commutative") { CHECK(Near(2.f * vec3(1.f, 2.f, 3.f), vec3(2.f, 4.f, 6.f))); }
    TEST_CASE("Operator / scalar") { CHECK(Near(vec3(2.f, 4.f, 6.f) / 2.f, vec3(1.f, 2.f, 3.f))); }
    TEST_CASE("Unary negation") { CHECK(Near(-vec3(1.f, 2.f, 3.f), vec3(-1.f, -2.f, -3.f))); }

    TEST_CASE("rgb aliases match xyz") {
        vec3 v(0.1f, 0.5f, 0.9f);
        CHECK(Near(v.r, v.x));
        CHECK(Near(v.g, v.y));
        CHECK(Near(v.b, v.z));
    }

    TEST_CASE("Dot of perpendicular vectors is zero") {
        CHECK(Near(Math::Dot(vec3(1.f, 0.f, 0.f), vec3(0.f, 1.f, 0.f)), 0.f));
    }

    TEST_CASE("Cross X x Y = Z") {
        CHECK(Near(Math::Cross(vec3(1.f, 0.f, 0.f), vec3(0.f, 1.f, 0.f)), vec3(0.f, 0.f, 1.f)));
    }

    TEST_CASE("Length of 3-4-0 vector is 5") { CHECK(Near(Math::Length(vec3(3.f, 4.f, 0.f)), 5.f)); }
    TEST_CASE("LengthSquared avoids sqrt") { CHECK(Near(Math::LengthSquared(vec3(3.f, 4.f, 0.f)), 25.f)); }

    TEST_CASE("Normalize produces unit length") {
        CHECK(Near(Math::Length(Math::Normalize(vec3(3.f, 4.f, 0.f))), 1.f));
    }

    TEST_CASE("Normalize of zero returns zero") {
        CHECK(Near(Math::Normalize(vec3(0.f, 0.f, 0.f)), vec3(0.f, 0.f, 0.f)));
    }

    TEST_CASE("Lerp at midpoint") {
        CHECK(Near(Math::Lerp(vec3(0.f, 0.f, 0.f), vec3(2.f, 4.f, 6.f), 0.5f), vec3(1.f, 2.f, 3.f)));
    }

    TEST_CASE("Saturate clamps") { CHECK(Near(Math::Saturate(vec3(-1.f, 0.5f, 2.f)), vec3(0.f, 0.5f, 1.f))); }
}

// ── vec4 ───────────────────────────────────────────────────────────────────
TEST_SUITE("Math::vec4") {
    TEST_CASE("Operator +") {
        CHECK(Near(vec4(1.f, 2.f, 3.f, 4.f) + vec4(1.f, 1.f, 1.f, 1.f), vec4(2.f, 3.f, 4.f, 5.f)));
    }

    TEST_CASE("Operator -") {
        CHECK(Near(vec4(2.f, 3.f, 4.f, 5.f) - vec4(1.f, 1.f, 1.f, 1.f), vec4(1.f, 2.f, 3.f, 4.f)));
    }

    TEST_CASE("Operator * scalar") { CHECK(Near(vec4(1.f, 2.f, 3.f, 4.f) * 2.f, vec4(2.f, 4.f, 6.f, 8.f))); }
    TEST_CASE("Unary negation") { CHECK(Near(-vec4(1.f, 2.f, 3.f, 4.f), vec4(-1.f, -2.f, -3.f, -4.f))); }

    TEST_CASE("rgba aliases match xyzw") {
        vec4 v(0.1f, 0.5f, 0.9f, 1.0f);
        CHECK(Near(v.r, v.x));
        CHECK(Near(v.g, v.y));
        CHECK(Near(v.b, v.z));
        CHECK(Near(v.a, v.w));
    }

    TEST_CASE("Lerp at midpoint") {
        CHECK(Near(Math::Lerp(vec4(0.f, 0.f, 0.f, 0.f), vec4(2.f, 4.f, 6.f, 8.f), 0.5f), vec4(1.f, 2.f, 3.f, 4.f)));
    }

    TEST_CASE("Saturate clamps") { CHECK(Near(Math::Saturate(vec4(-1.f, 0.5f, 2.f, 1.f)), vec4(0.f, 0.5f, 1.f, 1.f))); }

    TEST_CASE("PackRGBA packs red correctly") {
        uint32_t packed = Math::PackRGBA(vec4(1.f, 0.f, 0.f, 1.f));
        uint8_t r = packed >> 0 & 0xFF;
        uint8_t g = packed >> 8 & 0xFF;
        uint8_t b = packed >> 16 & 0xFF;
        uint8_t a = packed >> 24 & 0xFF;
        CHECK(r == 255);
        CHECK(g == 0);
        CHECK(b == 0);
        CHECK(a == 255);
    }

    TEST_CASE("PackRGBA clamps out-of-range values") {
        const uint32_t packed = Math::PackRGBA(vec4(2.f, -1.f, 0.5f, 1.f));
        const uint8_t r = packed >> 0 & 0xFF;
        const uint8_t g = packed >> 8 & 0xFF;
        CHECK(r == 255);
        CHECK(g == 0);
    }
}

// ── mat4 ───────────────────────────────────────────────────────────────────
TEST_SUITE("Math::mat4") {
    TEST_CASE("Identity has 1s on diagonal") {
        const auto [m] = Math::Identity();
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c)
                CHECK(Near(m[r][c], r == c ? 1.f : 0.f));
    }

    TEST_CASE("MatMul with identity returns same matrix") {
        const mat4 a = Math::TRS(vec3(1.f, 2.f, 3.f), vec3(0.f, 0.f, 0.f), vec3(1.f, 1.f, 1.f));
        CHECK(Near(Math::MatMul(a, Math::Identity()), a));
    }

    TEST_CASE("Transpose swaps rows and columns") {
        const mat4 mat = Math::TRS(vec3(1.f, 2.f, 3.f), vec3(0.f, 0.f, 0.f), vec3(1.f, 1.f, 1.f));
        const auto [m] = Math::Transpose(mat);
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c)
                CHECK(Near(m[r][c], mat.m[c][r]));
    }

    TEST_CASE("Double transpose returns original") {
        const mat4 m = Math::TRS(vec3(1.f, 2.f, 3.f), vec3(15.f, 30.f, 45.f), vec3(2.f, 2.f, 2.f));
        CHECK(Near(Math::Transpose(Math::Transpose(m)), m));
    }

    TEST_CASE("Translate stores position in last row") {
        auto [m] = Math::Translate(vec3(3.f, 5.f, 7.f));
        CHECK(Near(m[3][0], 3.f));
        CHECK(Near(m[3][1], 5.f));
        CHECK(Near(m[3][2], 7.f));
    }

    TEST_CASE("Scale stores scale on diagonal") {
        auto [m] = Math::Scale(vec3(2.f, 3.f, 4.f));
        CHECK(Near(m[0][0], 2.f));
        CHECK(Near(m[1][1], 3.f));
        CHECK(Near(m[2][2], 4.f));
    }

    TEST_CASE("TRS with no rotation and unit scale equals translate") {
        const mat4 a = Math::TRS(vec3(3.f, 5.f, 7.f), vec3(0.f, 0.f, 0.f), vec3(1.f, 1.f, 1.f));
        const mat4 b = Math::Translate(vec3(3.f, 5.f, 7.f));
        CHECK(Near(a, b));
    }

    TEST_CASE("TRS with no translation and no rotation equals scale") {
        const mat4 a = Math::TRS(vec3(0.f, 0.f, 0.f), vec3(0.f, 0.f, 0.f), vec3(2.f, 3.f, 4.f));
        const mat4 b = Math::Scale(vec3(2.f, 3.f, 4.f));
        CHECK(Near(a, b));
    }

    TEST_CASE("TRS 90 degree Z rotation maps X axis to Y axis") {
        // Row 0 is where local +X ends up (row-vector convention)
        auto [m] = Math::TRS(vec3(0.f, 0.f, 0.f), vec3(0.f, 0.f, 90.f), vec3(1.f, 1.f, 1.f));
        CHECK(Near(m[0][0], 0.f));
        CHECK(Near(m[0][1], 1.f));
        CHECK(Near(m[0][2], 0.f));
    }
}

// ── TRS rotation direction and scale order ─────────────────────────────────
// p' = p * TRS(...), exactly as the shaders transform vertices. Angles follow
// Jolt's Quat::sEulerAngles (X, then Y, then Z; counter-clockwise looking down
// each axis), so rendered bodies match simulated ones.

static vec3 Transform(const vec3& p, const mat4& m) {
    return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
            p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
            p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
}

TEST_SUITE("Math::TRS convention") {
    TEST_CASE("+90 about each axis rotates the next axis onto the one after it") {
        const vec3 one = {1.f, 1.f, 1.f}, zero = {0.f, 0.f, 0.f};
        CHECK(Near(Transform({1.f, 0.f, 0.f}, Math::TRS(zero, {0.f, 0.f, 90.f}, one)), vec3{0.f, 1.f, 0.f})); // Z: X -> Y
        CHECK(Near(Transform({0.f, 1.f, 0.f}, Math::TRS(zero, {90.f, 0.f, 0.f}, one)), vec3{0.f, 0.f, 1.f})); // X: Y -> Z
        CHECK(Near(Transform({0.f, 0.f, 1.f}, Math::TRS(zero, {0.f, 90.f, 0.f}, one)), vec3{1.f, 0.f, 0.f})); // Y: Z -> X
    }

    TEST_CASE("Rotations apply X first, then Y, then Z") {
        // X 90 then Z 90: +Y -> +Z (X) -> +Z (Z leaves Z alone)
        const mat4 m = Math::TRS({0.f, 0.f, 0.f}, {90.f, 0.f, 90.f}, {1.f, 1.f, 1.f});
        CHECK(Near(Transform({0.f, 1.f, 0.f}, m), vec3{0.f, 0.f, 1.f}));
        // +X: X leaves it alone, then Z turns it into +Y
        CHECK(Near(Transform({1.f, 0.f, 0.f}, m), vec3{0.f, 1.f, 0.f}));
    }

    TEST_CASE("Non-uniform scale stretches along the LOCAL axes (no shear)") {
        // Rotated 90 about Z and stretched 2x on local X: local X (now world +Y)
        // doubles, local Y (now world -X) stays unit length
        const mat4 m = Math::TRS({0.f, 0.f, 0.f}, {0.f, 0.f, 90.f}, {2.f, 1.f, 1.f});
        CHECK(Near(Transform({1.f, 0.f, 0.f}, m), vec3{0.f, 2.f, 0.f}));
        CHECK(Near(Transform({0.f, 1.f, 0.f}, m), vec3{-1.f, 0.f, 0.f}));

        // Local axes stay perpendicular for any rotation
        const mat4 r = Math::TRS({0.f, 0.f, 0.f}, {10.f, -30.f, 45.f}, {3.f, 0.5f, 2.f});
        const vec3 ax = {r.m[0][0], r.m[0][1], r.m[0][2]};
        const vec3 ay = {r.m[1][0], r.m[1][1], r.m[1][2]};
        const vec3 az = {r.m[2][0], r.m[2][1], r.m[2][2]};
        CHECK(Near(Math::Dot(ax, ay), 0.f));
        CHECK(Near(Math::Dot(ay, az), 0.f));
        CHECK(Near(Math::Dot(ax, az), 0.f));
        CHECK(Near(Math::Length(ax), 3.f));
        CHECK(Near(Math::Length(ay), 0.5f));
        CHECK(Near(Math::Length(az), 2.f));
    }

    TEST_CASE("Translation is applied after rotation and scale") {
        const mat4 m = Math::TRS({5.f, 0.f, 0.f}, {0.f, 0.f, 90.f}, {2.f, 2.f, 2.f});
        CHECK(Near(Transform({1.f, 0.f, 0.f}, m), vec3{5.f, 2.f, 0.f}));
    }
}

// ── DecomposeTRS ───────────────────────────────────────────────────────────
// Gizmo edits produce a matrix; the entity stores position / Euler / scale.
// DecomposeTRS must give values that rebuild the same matrix.

static void CheckRoundTrip(const vec3& pos, const vec3& euler, const vec3& scale) {
    CAPTURE(euler.x);
    CAPTURE(euler.y);
    CAPTURE(euler.z);
    const mat4 original = Math::TRS(pos, euler, scale);
    vec3 p, e, s;
    Math::DecomposeTRS(original, &p, &e, &s);
    CHECK(Near(Math::TRS(p, e, s), original));
    CHECK(Near(p, pos));
    CHECK(Near(s, scale));
}

TEST_SUITE("Math::DecomposeTRS") {
    TEST_CASE("Rebuilds the same matrix for general rotations and non-uniform scale") {
        CheckRoundTrip({1.f, 2.f, 3.f}, {10.f, -30.f, 45.f}, {2.f, 0.5f, 3.f});
        CheckRoundTrip({-4.f, 0.f, 7.f}, {170.f, 10.f, -120.f}, {1.f, 1.f, 1.f});
        CheckRoundTrip({0.f, 0.f, 0.f}, {-45.f, 89.9f, 30.f}, {0.25f, 4.f, 1.f});
    }

    TEST_CASE("Gives back the same angles away from the poles") {
        vec3 e;
        Math::DecomposeTRS(Math::TRS({}, {33.f, -12.f, 7.f}, {1.f, 2.f, 3.f}), nullptr, &e, nullptr);
        CHECK(Near(e, vec3{33.f, -12.f, 7.f}));
    }

    TEST_CASE("Gimbal lock (Y = +-90): angles differ but the matrix is the same") {
        CheckRoundTrip({}, {0.f, 90.f, 0.f}, {1.f, 1.f, 1.f});
        CheckRoundTrip({}, {25.f, 90.f, -40.f}, {1.f, 1.f, 1.f});
        CheckRoundTrip({}, {0.f, -90.f, 20.f}, {2.f, 1.f, 1.f});
    }

    TEST_CASE("Local from world: world * inverse(parent world) decomposes to the child's local TRS") {
        const mat4 parent = Math::TRS({5.f, 0.f, 0.f}, {0.f, 45.f, 0.f}, {2.f, 2.f, 2.f});
        const mat4 local  = Math::TRS({1.f, 2.f, 3.f}, {15.f, 0.f, 30.f}, {1.f, 0.5f, 1.f});
        const mat4 world  = Math::MatMul(local, parent); // row vectors: child first, then parent

        vec3 p, e, s;
        Math::DecomposeTRS(Math::MatMul(world, Math::Inverse(parent)), &p, &e, &s);
        CHECK(Near(Math::TRS(p, e, s), local));
    }
}

// ── mat4 transform correctness ─────────────────────────────────────────────
// These tests verify the row-major mul(vec, mat) convention used throughout
// the renderer. A silent transpose bug here causes invisible geometry.
TEST_SUITE("Math::mat4 transform") {
    TEST_CASE("TRS translation is stored in last row") {
        const auto [m] = Math::TRS({3.f, 5.f, 7.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        CHECK(Near(m[3][0], 3.f));
        CHECK(Near(m[3][1], 5.f));
        CHECK(Near(m[3][2], 7.f));
        CHECK(Near(m[3][3], 1.f));
    }

    TEST_CASE("TRS scale and translation are independent") {
        const auto [m] = Math::TRS({1.f, 2.f, 3.f}, {0.f, 0.f, 0.f}, {2.f, 3.f, 4.f});
        CHECK(Near(m[0][0], 2.f));
        CHECK(Near(m[1][1], 3.f));
        CHECK(Near(m[2][2], 4.f));
        CHECK(Near(m[3][0], 1.f));
        CHECK(Near(m[3][1], 2.f));
        CHECK(Near(m[3][2], 3.f));
    }

    TEST_CASE("Identity has correct layout for row-major vec * mat") {
        const auto [m] = Math::Identity();
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c)
                CHECK(Near(m[r][c], r == c ? 1.f : 0.f));
    }

    TEST_CASE("MatMul T then S is not equal to S then T") {
        const mat4 T = Math::Translate({1.f, 0.f, 0.f});
        const mat4 S = Math::Scale({2.f, 2.f, 2.f});
        CHECK_FALSE(Near(Math::MatMul(T, S), Math::MatMul(S, T)));
    }

    TEST_CASE("Inverse-transpose gives correct normal transform for non-uniform scale") {
        // For world = diag(2,1,1), inverse-transpose = diag(0.5,1,1).
        // Column-normalization — the previously broken approach — produces identity
        // for any scale-only matrix, leaving normals untilted regardless of scale.
        const mat4 world     = Math::Scale({2.f, 1.f, 1.f});
        const mat4 normalMat = Math::Transpose(Math::Inverse(world));

        // Upper 3x3 of inverse-transpose(diag(2,1,1)) must be diag(0.5,1,1)
        CHECK(Near(normalMat.m[0][0], 0.5f));
        CHECK(Near(normalMat.m[1][1], 1.0f));
        CHECK(Near(normalMat.m[2][2], 1.0f));
        CHECK(Near(normalMat.m[0][1], 0.0f));
        CHECK(Near(normalMat.m[1][0], 0.0f));

        // Apply as a row-vector transform: n' = n * normalMat (row convention, as in HLSL).
        // A normal at 45 degrees between X and Y must be tilted away from the stretched X axis.
        const float inv_sqrt2 = 1.f / sqrtf(2.f);
        const vec3  n         = {inv_sqrt2, inv_sqrt2, 0.f};
        const vec3  nPrime    = Math::Normalize({
            n.x * normalMat.m[0][0] + n.y * normalMat.m[1][0] + n.z * normalMat.m[2][0],
            n.x * normalMat.m[0][1] + n.y * normalMat.m[1][1] + n.z * normalMat.m[2][1],
            n.x * normalMat.m[0][2] + n.y * normalMat.m[1][2] + n.z * normalMat.m[2][2],
        });

        // Correct result: ~(0.447, 0.894, 0) — tilted toward Y, away from stretched X.
        // Column-normalization would give ~(0.707, 0.707, 0) — unchanged.
        CHECK(nPrime.x < inv_sqrt2 - EPSILON);  // pulled away from X
        CHECK(nPrime.y > inv_sqrt2 + EPSILON);  // pushed toward Y
        CHECK(Near(Math::Length(nPrime), 1.f)); // still unit length after normalize
    }
}

// ── CameraMath (scene cameras) ─────────────────────────────────────────────

// Point (world space) → view space, vec * mat
static vec3 ToView(const mat4& view, const vec3& p) {
    return {p.x * view.m[0][0] + p.y * view.m[1][0] + p.z * view.m[2][0] + view.m[3][0],
            p.x * view.m[0][1] + p.y * view.m[1][1] + p.z * view.m[2][1] + view.m[3][1],
            p.x * view.m[0][2] + p.y * view.m[1][2] + p.z * view.m[2][2] + view.m[3][2]};
}

TEST_SUITE("CameraMath") {
    TEST_CASE("Identity transform looks down -Z: a point in front has positive view depth") {
        const mat4 view = CameraMath::ViewFromWorld(Math::Identity());
        CHECK(Near(ToView(view, {0.f, 0.f, -5.f}), vec3{0.f, 0.f, 5.f}));
        CHECK(Near(ToView(view, {1.f, 0.f, 0.f}), vec3{1.f, 0.f, 0.f})); // +X is right
        CHECK(Near(ToView(view, {0.f, 1.f, 0.f}), vec3{0.f, 1.f, 0.f})); // +Y is up
    }

    TEST_CASE("The camera position maps to the view-space origin") {
        const vec3 position = {3.f, 2.f, -7.f};
        const mat4 view     = CameraMath::ViewFromWorld(Math::TRS(position, {15.f, 40.f, 0.f}, {1.f, 1.f, 1.f}));
        CHECK(Near(ToView(view, position), vec3{0.f, 0.f, 0.f}));
    }

    TEST_CASE("Scale in the world matrix is ignored") {
        const vec3 position = {1.f, 2.f, 3.f};
        const vec3 rotation = {10.f, -30.f, 5.f};
        const mat4 a = CameraMath::ViewFromWorld(Math::TRS(position, rotation, {1.f, 1.f, 1.f}));
        const mat4 b = CameraMath::ViewFromWorld(Math::TRS(position, rotation, {4.f, 0.5f, 2.f}));
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) CHECK(Near(a.m[r][c], b.m[r][c]));
    }

    TEST_CASE("Projection puts the near plane at depth 0 and the far plane at depth 1") {
        CameraDesc desc;
        desc.nearPlane = 0.5f;
        desc.farPlane  = 200.f;
        const mat4 proj = CameraMath::Projection(desc, 16.f / 9.f);

        // Clip z / w for a view-space point on the axis at depth d
        auto depth = [&](const float d) { return (d * proj.m[2][2] + proj.m[3][2]) / (d * proj.m[2][3]); };
        CHECK(Near(depth(desc.nearPlane), 0.f));
        CHECK(Near(depth(desc.farPlane), 1.f));
    }
}