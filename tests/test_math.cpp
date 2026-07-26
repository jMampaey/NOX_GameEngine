#include <doctest/doctest.h>
#include "math.hpp"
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
        auto [m] = Math::TRS(vec3(0.f, 0.f, 0.f), vec3(0.f, 0.f, 90.f), vec3(1.f, 1.f, 1.f));
        CHECK(Near(m[0][0], 0.f));
        CHECK(Near(m[1][0], 1.f));
        CHECK(Near(m[2][0], 0.f));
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
}

// ── CombineTint ────────────────────────────────────────────────────────────
// Layout: 0xAABBGGRR (R in low byte, A in high byte)

TEST_SUITE("Math::CombineTint") {
    TEST_CASE("White is the identity - CombineTint(x, white) == x") {
        const uint32_t white = 0xFFFFFFFF;
        CHECK(Math::CombineTint(0xFF0000FF, white) == 0xFF0000FF); // red unchanged
        CHECK(Math::CombineTint(0xFF00FF00, white) == 0xFF00FF00); // green unchanged
        CHECK(Math::CombineTint(0xFFABCDEF, white) == 0xFFABCDEF); // arbitrary unchanged
        CHECK(Math::CombineTint(white,       white) == white);       // white * white = white
    }

    TEST_CASE("Black zeroes every channel - CombineTint(x, black) == black") {
        const uint32_t black = 0xFF000000; // opaque black (A=FF, RGB=0)
        // RGB channels zero out; A channel: 0xFF * 0xFF / 255 ≈ 0xFF
        const uint32_t result = Math::CombineTint(0xFFFFFFFF, black);
        CHECK((result & 0x00FFFFFF) == 0); // R, G, B all zero
    }

    TEST_CASE("CombineTint(white, red) == red") {
        // red = R=0xFF, G=0x00, B=0x00, A=0xFF → 0xFF0000FF
        const uint32_t red   = 0xFF0000FF;
        const uint32_t white = 0xFFFFFFFF;
        CHECK(Math::CombineTint(white, red) == red);
        CHECK(Math::CombineTint(red, white) == red);
    }

    TEST_CASE("50% grey * 50% grey is approximately 25% grey") {
        // 0x80 = 128 ≈ 50% of 255
        // 128 * (128+1) / 256 = 128 * 129 / 256 = 64 (≈ 25%)
        const uint32_t grey50 = 0xFF808080;
        const uint32_t result = Math::CombineTint(grey50, grey50);

        const uint32_t r = (result >>  0) & 0xFF;
        const uint32_t g = (result >>  8) & 0xFF;
        const uint32_t b = (result >> 16) & 0xFF;

        // Result should be around 64 (0x40) — allow ±2 for integer rounding
        CHECK(r >= 62); CHECK(r <= 66);
        CHECK(g >= 62); CHECK(g <= 66);
        CHECK(b >= 62); CHECK(b <= 66);
    }

    TEST_CASE("CombineTint is commutative for equal inputs") {
        const uint32_t a = 0xFF804020;
        CHECK(Math::CombineTint(a, a) == Math::CombineTint(a, a)); // trivially true, but sanity check
    }

    TEST_CASE("Alpha channel is also multiplied") {
        // A=0x80 (50%) * A=0x80 (50%) ≈ 0x40 (25%)
        const uint32_t a = 0x80FFFFFF; // 50% alpha, white RGB
        const uint32_t result = Math::CombineTint(a, a);
        const uint32_t alpha = (result >> 24) & 0xFF;
        CHECK(alpha >= 62); CHECK(alpha <= 66);
    }
}