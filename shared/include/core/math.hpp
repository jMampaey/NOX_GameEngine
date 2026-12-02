#pragma once

#include "types.hpp"
#include <cmath>

/// @file
/// Math helpers for vec2/vec3/vec4/mat4: products, interpolation, colour packing and transforms.

/// Math helpers. All matrices follow the engine's row-vector convention
/// (`p' = p * M`, as in the shaders: `mul(float4(p, 1), World)`).
namespace Math {
    /// @name Constants
    /// @{
    inline constexpr auto PI = 3.14159265358979323846f; ///< Pi.
    inline constexpr float TO_RAD = PI / 180.f;         ///< Multiply degrees by this to get radians.
    inline constexpr float TO_DEG = 180.f / PI;         ///< Multiply radians by this to get degrees.
    /// @}

    /// @name Scalars
    /// @{

    /// @param v Value. @param min Lower bound. @param max Upper bound.
    /// @return @p v limited to [@p min, @p max].
    inline float Clamp(const float v, const float min, const float max) {
        if (v < min) return min;
        if (v > max) return max;
        return v;
    }

    /// @param a Start. @param b End. @param t Blend factor; 0 gives @p a, 1 gives @p b.
    /// @return `a + (b - a) * t`.
    inline float Lerp(const float a, const float b, const float t) { return a + (b - a) * t; }
    /// @param v Value. @return @p v limited to [0, 1].
    inline float Saturate(const float v) { return Clamp(v, 0.f, 1.f); }

    /// @}

    /// @name vec2
    /// @{

    /// @param a First vector. @param b Second vector. @return Dot product.
    inline float Dot(const vec2& a, const vec2& b) { return a.x * b.x + a.y * b.y; }
    /// @param v Vector. @return Squared length (cheaper than Length()).
    inline float LengthSquared(const vec2& v) { return Dot(v, v); }
    /// @param v Vector. @return Length.
    inline float Length(const vec2& v) { return sqrtf(LengthSquared(v)); }

    /// @param v Vector. @return Unit vector in the same direction, or zero for a (near-)zero vector.
    inline vec2 Normalize(const vec2& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f};
        return v / len;
    }

    /// @param a Start. @param b End. @param t Blend factor. @return Component-wise lerp.
    inline vec2 Lerp(const vec2& a, const vec2& b, const float t) { return a + (b - a) * t; }

    /// @param v Vector. @param min Lower bound. @param max Upper bound. @return Each component clamped.
    inline vec2 Clamp(const vec2& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max)};
    }

    /// @param v Vector. @return Each component limited to [0, 1].
    inline vec2 Saturate(const vec2& v) { return Clamp(v, 0.f, 1.f); }

    /// @}

    /// @name vec3
    /// @{

    /// @param a First vector. @param b Second vector. @return Dot product.
    inline float Dot(const vec3& a, const vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    /// @param v Vector. @return Squared length (cheaper than Length()).
    inline float LengthSquared(const vec3& v) { return Dot(v, v); }
    /// @param v Vector. @return Length.
    inline float Length(const vec3& v) { return sqrtf(LengthSquared(v)); }

    /// @param v Vector. @return Unit vector in the same direction, or zero for a (near-)zero vector.
    inline vec3 Normalize(const vec3& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f, 0.f};
        return v / len;
    }

    /// @param a First vector. @param b Second vector. @return Cross product `a x b`.
    inline vec3 Cross(const vec3& a, const vec3& b) {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    /// @param a Start. @param b End. @param t Blend factor. @return Component-wise lerp.
    inline vec3 Lerp(const vec3& a, const vec3& b, const float t) { return a + (b - a) * t; }

    /// @param v Vector. @param min Lower bound. @param max Upper bound. @return Each component clamped.
    inline vec3 Clamp(const vec3& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max), Clamp(v.z, min, max)};
    }

    /// @param v Vector. @return Each component limited to [0, 1].
    inline vec3 Saturate(const vec3& v) { return Clamp(v, 0.f, 1.f); }

    /// @}

    /// @name vec4
    /// @{

    /// @param a First vector. @param b Second vector. @return Dot product.
    inline float Dot(const vec4& a, const vec4& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
    /// @param v Vector. @return Squared length (cheaper than Length()).
    inline float LengthSquared(const vec4& v) { return Dot(v, v); }
    /// @param v Vector. @return Length.
    inline float Length(const vec4& v) { return sqrtf(LengthSquared(v)); }

    /// @param v Vector. @return Unit vector in the same direction, or zero for a (near-)zero vector.
    inline vec4 Normalize(const vec4& v) {
        const float len = Length(v);
        if (len < 1e-6f) return {0.f, 0.f, 0.f, 0.f};
        return v / len;
    }

    /// @param a Start. @param b End. @param t Blend factor. @return Component-wise lerp.
    inline vec4 Lerp(const vec4& a, const vec4& b, const float t) { return a + (b - a) * t; }

    /// @param v Vector. @param min Lower bound. @param max Upper bound. @return Each component clamped.
    inline vec4 Clamp(const vec4& v, const float min, const float max) {
        return {Clamp(v.x, min, max), Clamp(v.y, min, max), Clamp(v.z, min, max), Clamp(v.w, min, max)};
    }

    /// @param v Vector. @return Each component limited to [0, 1].
    inline vec4 Saturate(const vec4& v) { return Clamp(v, 0.f, 1.f); }

    /// @}

    /// @name Colours
    /// @{

    /// Packs an RGBA colour into 32 bits, matching ImGui's colour format (R in the low byte).
    /// @param c Colour; each channel is clamped to [0, 1].
    /// @return Packed RGBA8.
    inline uint32_t PackRGBA(const vec4& c) {
        const auto r = static_cast<uint8_t>(Saturate(c.r) * 255.f);
        const auto g = static_cast<uint8_t>(Saturate(c.g) * 255.f);
        const auto b = static_cast<uint8_t>(Saturate(c.b) * 255.f);
        const auto a = static_cast<uint8_t>(Saturate(c.a) * 255.f);
        return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(g) << 8) |
               static_cast<uint32_t>(r);
    }

    /// Multiplies two packed RGBA8 tints channel by channel.
    ///
    /// Each byte is treated as a value in [0, 255] representing [0.0, 1.0].
    /// White (0xFFFFFFFF) is the identity: `CombineTint(x, white) == x`. Used to
    /// merge a material's base tint with a per-entity tint override.
    /// @param a First tint.
    /// @param b Second tint.
    /// @return The combined tint.
    inline uint32_t CombineTint(const uint32_t a, const uint32_t b) {
        const uint32_t r = ((a & 0x000000FF)       * ((b & 0x000000FF)       + 1)) >> 8;
        const uint32_t g = (((a & 0x0000FF00) >> 8) * (((b & 0x0000FF00) >> 8) + 1)) >> 8;
        const uint32_t bl= (((a & 0x00FF0000) >>16) * (((b & 0x00FF0000) >>16) + 1)) >> 8;
        const uint32_t al= (((a & 0xFF000000) >>24) * (((b & 0xFF000000) >>24) + 1)) >> 8;
        return (al << 24) | (bl << 16) | (g << 8) | r;
    }

    /// @}

    /// @name mat4
    /// @{

    /// @return The identity matrix.
    inline mat4 Identity() {
        mat4 m = {};
        m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.f;
        return m;
    }

    /// @param a Matrix. @return Its transpose.
    inline mat4 Transpose(const mat4& a) {
        mat4 result = {};
        for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) result.m[r][c] = a.m[c][r];
        return result;
    }

    /// Inverts a 4x4 matrix using cofactor expansion.
    ///
    /// Used e.g. for the inverse-transpose world matrix that transforms normals.
    /// @param a Matrix to invert.
    /// @return The inverse, or the identity for a degenerate matrix (determinant 0).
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

    /// Multiplies two row-major matrices.
    /// @param a Left matrix (applied first to a row vector).
    /// @param b Right matrix.
    /// @return `a * b`.
    inline mat4 MatMul(const mat4& a, const mat4& b) {
        mat4 result = {};
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c) for (auto k = 0; k < 4; ++k) result.m[r][c] += a.m[r][k] * b.m[k][c];
        return result;
    }

    /// @}

    /// @name Transforms
    /// @{

    /// @param pos Translation. @return A translation matrix (translation in row 3).
    inline mat4 Translate(const vec3& pos) {
        mat4 m = Identity();
        m.m[3][0] = pos.x;
        m.m[3][1] = pos.y;
        m.m[3][2] = pos.z;
        return m;
    }

    /// @param scale Scale per axis. @return A scale matrix.
    inline mat4 Scale(const vec3& scale) {
        mat4 m = Identity();
        m.m[0][0] = scale.x;
        m.m[1][1] = scale.y;
        m.m[2][2] = scale.z;
        return m;
    }

    /// Builds a combined scale-rotate-translate matrix: `M = S * R * T`.
    ///
    /// Scales along the local axes first, then rotates, then translates.
    /// Row i of the upper 3x3 is local axis i in world space, times scale[i];
    /// row 3 is the translation.
    ///
    /// **Rotation:** Euler angles in degrees, applied X first, then Y, then Z
    /// (`R = Rz * Ry * Rx` for column vectors). That's the same order as Jolt's
    /// `Quat::sEulerAngles` / `GetEulerAngles`, so rendered and simulated
    /// bodies agree. A positive angle rotates counter-clockwise looking down
    /// the axis toward the origin, e.g. +90 degrees about Z turns +X into +Y.
    /// @param pos           Translation.
    /// @param euler_degrees Rotation, Euler degrees (X, then Y, then Z).
    /// @param scale         Scale per local axis.
    /// @return The world matrix.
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

    /// Splits a transform back into position, rotation and scale: the inverse of TRS().
    ///
    /// Works for a matrix built by TRS() or a product of them (e.g. after a
    /// gizmo edit). Euler angles use the same convention as TRS(). Scale is
    /// always positive: a mirrored matrix comes back as a rotation plus
    /// positive scale. At the gimbal-lock pole (Y rotation of ±90 degrees) Z
    /// is set to 0 and X absorbs the combined roll, so `TRS(decomposed)` still
    /// equals the input.
    /// @param m                    The transform.
    /// @param[out] outPos          Receives the translation; may be null.
    /// @param[out] outEulerDegrees Receives the rotation; may be null.
    /// @param[out] outScale        Receives the scale; may be null.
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

    /// @}
}