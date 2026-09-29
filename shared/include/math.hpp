#pragma once

#include "types.hpp"
#include <cmath>

namespace Math {
    // ── Constants ──────────────────────────────────────────────────────────
    inline constexpr auto PI = 3.14159265358979323846f;
    inline constexpr float TO_RAD = PI / 180.f;
    inline constexpr float TO_DEG = 180.f / PI;

    // ── Scalar utilities ───────────────────────────────────────────────────
    inline float Clamp(const float v, const float min, const float max) {
        if (v < min) return min;
        if (v > max) return max;
        return v;
    }

    inline float Lerp(const float a, const float b, const float t) { return a + (b - a) * t; }
    inline float Saturate(const float v) { return Clamp(v, 0.f, 1.f); }

    // ── vec2 ───────────────────────────────────────────────────────────────
    inline float Dot(const vec2& a, const vec2& b) { return a.x * b.x + a.y * b.y; }
    inline float LengthSquared(const vec2& v) { return Dot(v, v); }
    inline float Length(const vec2& v) { return sqrtf(LengthSquared(v)); }

    inline vec2 Normalize(const vec2& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f};
        return v / len;
    }

    inline vec2 Lerp(const vec2& a, const vec2& b, const float t) { return a + (b - a) * t; }

    inline vec2 Clamp(const vec2& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max)};
    }

    inline vec2 Saturate(const vec2& v) { return Clamp(v, 0.f, 1.f); }

    // ── vec3 ───────────────────────────────────────────────────────────────
    inline float Dot(const vec3& a, const vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline float LengthSquared(const vec3& v) { return Dot(v, v); }
    inline float Length(const vec3& v) { return sqrtf(LengthSquared(v)); }

    inline vec3 Normalize(const vec3& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f, 0.f};
        return v / len;
    }

    inline vec3 Cross(const vec3& a, const vec3& b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    inline vec3 Lerp(const vec3& a, const vec3& b, const float t) { return a + (b - a) * t; }

    inline vec3 Clamp(const vec3& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max), Clamp(v.z, min, max)};
    }

    inline vec3 Saturate(const vec3& v) { return Clamp(v, 0.f, 1.f); }

    // ── vec4 ───────────────────────────────────────────────────────────────
    inline float Dot(const vec4& a, const vec4& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
    inline float LengthSquared(const vec4& v) { return Dot(v, v); }
    inline float Length(const vec4& v) { return sqrtf(LengthSquared(v)); }

    inline vec4 Normalize(const vec4& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f, 0.f, 0.f};
        return v / len;
    }

    inline vec4 Lerp(const vec4& a, const vec4& b, const float t) { return a + (b - a) * t; }

    inline vec4 Clamp(const vec4& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max), Clamp(v.z, min, max), Clamp(v.w, min, max)};
    }

    inline vec4 Saturate(const vec4& v) { return Clamp(v, 0.f, 1.f); }

    // Pack a vec4 RGBA color into a 32-bit integer — matches ImGui's color format
    inline uint32_t PackRGBA(const vec4& c) {
        const auto r = static_cast<uint8_t>(Saturate(c.r) * 255.f);
        const auto g = static_cast<uint8_t>(Saturate(c.g) * 255.f);
        const auto b = static_cast<uint8_t>(Saturate(c.b) * 255.f);
        const auto a = static_cast<uint8_t>(Saturate(c.a) * 255.f);
        return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(g) << 8) |
               static_cast<uint32_t>(r);
    }

    // Multiply two packed RGBA8 tints channel-by-channel.
    // Each byte is treated as a value in [0, 255] representing [0.0, 1.0].
    // White (0xFFFFFFFF) is the multiplicative identity — CombineTint(x, white) == x.
    // Used to merge a MaterialAsset's base tint with a per-entity tint override.
    inline uint32_t CombineTint(const uint32_t a, const uint32_t b) {
        const uint32_t r = ((a & 0x000000FF)       * ((b & 0x000000FF)       + 1)) >> 8;
        const uint32_t g = (((a & 0x0000FF00) >> 8) * (((b & 0x0000FF00) >> 8) + 1)) >> 8;
        const uint32_t bl= (((a & 0x00FF0000) >>16) * (((b & 0x00FF0000) >>16) + 1)) >> 8;
        const uint32_t al= (((a & 0xFF000000) >>24) * (((b & 0xFF000000) >>24) + 1)) >> 8;
        return (al << 24) | (bl << 16) | (g << 8) | r;
    }

    // ── mat4 ───────────────────────────────────────────────────────────────
    inline mat4 Identity() {
        mat4 m = {};
        m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.f;
        return m;
    }

    inline mat4 Transpose(const mat4& a) {
        mat4 result = {};
        for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) result.m[r][c] = a.m[c][r];
        return result;
    }

    // Inverse of a 4x4 matrix using cofactor expansion.
    // Returns the identity on failure (degenerate matrix).
    // Used for computing the inverse-transpose world matrix for normal transforms.
    inline mat4 Inverse(const mat4& a) {
        const float* m = &a.m[0][0];
        float inv[16];

        inv[0]  =  m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
        inv[4]  = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
        inv[8]  =  m[4]*m[9]*m[15]  - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
        inv[12] = -m[4]*m[9]*m[14]  + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
        inv[1]  = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
        inv[5]  =  m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
        inv[9]  = -m[0]*m[9]*m[15]  + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
        inv[13] =  m[0]*m[9]*m[14]  - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
        inv[2]  =  m[1]*m[6]*m[15]  - m[1]*m[7]*m[14]  - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7]  - m[13]*m[3]*m[6];
        inv[6]  = -m[0]*m[6]*m[15]  + m[0]*m[7]*m[14]  + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7]  + m[12]*m[3]*m[6];
        inv[10] =  m[0]*m[5]*m[15]  - m[0]*m[7]*m[13]  - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7]  - m[12]*m[3]*m[5];
        inv[14] = -m[0]*m[5]*m[14]  + m[0]*m[6]*m[13]  + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6]  + m[12]*m[2]*m[5];
        inv[3]  = -m[1]*m[6]*m[11]  + m[1]*m[7]*m[10]  + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7]   + m[9]*m[3]*m[6];
        inv[7]  =  m[0]*m[6]*m[11]  - m[0]*m[7]*m[10]  - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7]   - m[8]*m[3]*m[6];
        inv[11] = -m[0]*m[5]*m[11]  + m[0]*m[7]*m[9]   + m[4]*m[1]*m[11] - m[4]*m[3]*m[9]  - m[8]*m[1]*m[7]   + m[8]*m[3]*m[5];
        inv[15] =  m[0]*m[5]*m[10]  - m[0]*m[6]*m[9]   - m[4]*m[1]*m[10] + m[4]*m[2]*m[9]  + m[8]*m[1]*m[6]   - m[8]*m[2]*m[5];

        float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
        if (det == 0.f) return Identity(); // degenerate — return identity

        det = 1.f / det;
        mat4 result = {};
        for (auto i = 0; i < 16; ++i) (&result.m[0][0])[i] = inv[i] * det;
        return result;
    }

    // Row-major matrix multiplication: result = a * b
    inline mat4 MatMul(const mat4& a, const mat4& b) {
        mat4 result = {};
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c) for (auto k = 0; k < 4; ++k) result.m[r][c] += a.m[r][k] * b.m[k][c];
        return result;
    }

    // ── Transform matrices ─────────────────────────────────────────────────
    inline mat4 Translate(const vec3& pos) {
        mat4 m = Identity();
        m.m[3][0] = pos.x;
        m.m[3][1] = pos.y;
        m.m[3][2] = pos.z;
        return m;
    }

    inline mat4 Scale(const vec3& scale) {
        mat4 m = Identity();
        m.m[0][0] = scale.x;
        m.m[1][1] = scale.y;
        m.m[2][2] = scale.z;
        return m;
    }

    // Combined TRS matrix for the engine's row-vector convention (p' = p * M,
    // as in the shaders: mul(float4(p, 1), World)). M = S * R * T:
    // scale along the LOCAL axes first, then rotate, then translate.
    //   Row i of the upper 3x3 = local axis i in world space, times scale[i]
    //   Row 3 = translation
    //
    // Rotation: Euler angles in degrees, applied X first, then Y, then Z
    // (R = Rz * Ry * Rx for column vectors) — the same order as Jolt's
    // Quat::sEulerAngles / GetEulerAngles, so rendered and simulated bodies agree.
    // A positive angle rotates counter-clockwise looking down the axis toward
    // the origin, e.g. +90 degrees about Z turns +X into +Y.
    inline mat4 TRS(const vec3& pos, const vec3& euler_degrees, const vec3& scale) {
        const float cx = cosf(euler_degrees.x * TO_RAD);
        const float sx = sinf(euler_degrees.x * TO_RAD);
        const float cy = cosf(euler_degrees.y * TO_RAD);
        const float sy = sinf(euler_degrees.y * TO_RAD);
        const float cz = cosf(euler_degrees.z * TO_RAD);
        const float sz = sinf(euler_degrees.z * TO_RAD);

        // Column-vector rotation R = Rz * Ry * Rx
        const float r00 = cy * cz, r01 = sx * sy * cz - cx * sz, r02 = cx * sy * cz + sx * sz;
        const float r10 = cy * sz, r11 = sx * sy * sz + cx * cz, r12 = cx * sy * sz - sx * cz;
        const float r20 = -sy,     r21 = sx * cy,                r22 = cx * cy;

        // Row-vector matrix: the transpose of R, each row scaled by its axis
        mat4 m = {};
        m.m[0][0] = r00 * scale.x; m.m[0][1] = r10 * scale.x; m.m[0][2] = r20 * scale.x;
        m.m[1][0] = r01 * scale.y; m.m[1][1] = r11 * scale.y; m.m[1][2] = r21 * scale.y;
        m.m[2][0] = r02 * scale.z; m.m[2][1] = r12 * scale.z; m.m[2][2] = r22 * scale.z;
        m.m[3][0] = pos.x;
        m.m[3][1] = pos.y;
        m.m[3][2] = pos.z;
        m.m[3][3] = 1.f;
        return m;
    }

    // Inverse of TRS: splits a transform built by Math::TRS (or a product of
    // them, e.g. after a gizmo edit) back into position, Euler degrees (same
    // convention as TRS: X, then Y, then Z) and scale. Scale is always
    // positive: a mirrored matrix comes back as a rotation plus positive scale.
    // At the gimbal-lock pole (Y rotation of +-90 degrees) Z is set to 0 and
    // X absorbs the combined roll, so TRS(decomposed) still equals the input.
    inline void DecomposeTRS(const mat4& m, vec3* outPos, vec3* outEulerDegrees, vec3* outScale) {
        const vec3 row0 = {m.m[0][0], m.m[0][1], m.m[0][2]};
        const vec3 row1 = {m.m[1][0], m.m[1][1], m.m[1][2]};
        const vec3 row2 = {m.m[2][0], m.m[2][1], m.m[2][2]};
        const vec3 scale = {Length(row0), Length(row1), Length(row2)};

        if (outPos) *outPos = {m.m[3][0], m.m[3][1], m.m[3][2]};
        if (outScale) *outScale = scale;
        if (!outEulerDegrees) return;

        // Rows of TRS are scale[i] * (column i of R = Rz * Ry * Rx), so the
        // normalised rows give n[i][j] = R[j][i]
        const vec3 n0 = scale.x > 1e-8f ? row0 / scale.x : vec3{1.f, 0.f, 0.f};
        const vec3 n1 = scale.y > 1e-8f ? row1 / scale.y : vec3{0.f, 1.f, 0.f};
        const vec3 n2 = scale.z > 1e-8f ? row2 / scale.z : vec3{0.f, 0.f, 1.f};

        // n0 = (cy*cz, cy*sz, -sy), n1.z = sx*cy, n2.z = cx*cy
        const float sy = Clamp(-n0.z, -1.f, 1.f);
        const float cy = sqrtf(n0.x * n0.x + n0.y * n0.y);
        const float y  = atan2f(sy, cy);
        float x, z;
        if (cy > 1e-6f) {
            x = atan2f(n1.z, n2.z);
            z = atan2f(n0.y, n0.x);
        } else {
            // cy == 0: only x - z (sy = 1) or x + z (sy = -1) is defined. With
            // z = 0: n1.x = sx*sy and n1.y = cx
            z = 0.f;
            x = atan2f(n1.x * sy, n1.y);
        }
        *outEulerDegrees = {x * TO_DEG, y * TO_DEG, z * TO_DEG};
    }
}