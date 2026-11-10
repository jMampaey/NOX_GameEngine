#pragma once

#include "math.hpp"

#include <cmath>

/// @file
/// Quaternion and translation / rotation / scale helpers for skeletal
/// animation, shared by the cooker (resampling, skeleton baking) and the
/// runtime (pose sampling, skinning matrices).
///
/// Conventions:
/// - A quaternion is a vec4 (x, y, z, w), unit length, rotating column
///   vectors the way glTF stores them.
/// - Matrices are the engine's row-vector matrices (`p' = p * M`), so a joint's
///   model matrix is `local * parentModel`.

namespace Math {

    /// @name Quaternions
    /// @{

    /// @return The identity rotation (0, 0, 0, 1).
    inline vec4 QuatIdentity() { return {0.f, 0.f, 0.f, 1.f}; }

    /// @param q Quaternion. @return @p q at unit length, or the identity for a (near-)zero one.
    inline vec4 QuatNormalize(const vec4& q) {
        const float lengthSquared = LengthSquared(q);
        if (!(lengthSquared > 1e-12f)) return QuatIdentity();
        return q / sqrtf(lengthSquared);
    }

    /// Normalised linear interpolation along the shorter arc.
    ///
    /// Cheap, and close to Slerp for the small steps between animation frames
    /// (Skeletal animation, D3).
    /// @param a Start (unit). @param b End (unit). @param t Blend factor; 0 gives @p a, 1 gives @p b.
    /// @return A unit quaternion.
    inline vec4 QuatNlerp(const vec4& a, const vec4& b, const float t) {
        const vec4 end = Dot(a, b) < 0.f ? -b : b; // q and -q are the same rotation: take the short way
        return QuatNormalize(Lerp(a, end, t));
    }

    /// Spherical linear interpolation along the shorter arc: constant angular speed.
    /// @param a Start (unit). @param b End (unit). @param t Blend factor; 0 gives @p a, 1 gives @p b.
    /// @return A unit quaternion.
    inline vec4 QuatSlerp(const vec4& a, const vec4& b, const float t) {
        vec4  end = b;
        float cosAngle = Dot(a, b);
        if (cosAngle < 0.f) {
            end      = -b;
            cosAngle = -cosAngle;
        }
        if (cosAngle > 0.9995f) return QuatNlerp(a, end, t); // nearly parallel: sin(angle) ~ 0
        const float angle = acosf(Clamp(cosAngle, -1.f, 1.f));
        const float sinAngle = sinf(angle);
        const float wa = sinf((1.f - t) * angle) / sinAngle;
        const float wb = sinf(t * angle) / sinAngle;
        return QuatNormalize(a * wa + end * wb);
    }

    /// Unit quaternion of a rotation matrix.
    /// @param R Rotation for column vectors, `R[row][column]`; orthonormal, determinant +1.
    /// @return The rotation as a unit quaternion.
    inline vec4 QuatFromRotation(const float R[3][3]) {
        const float trace = R[0][0] + R[1][1] + R[2][2];
        vec4        q;
        if (trace > 0.f) {
            const float s = sqrtf(trace + 1.f) * 2.f;
            q = {(R[2][1] - R[1][2]) / s, (R[0][2] - R[2][0]) / s, (R[1][0] - R[0][1]) / s, 0.25f * s};
        } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
            const float s = sqrtf(1.f + R[0][0] - R[1][1] - R[2][2]) * 2.f;
            q = {0.25f * s, (R[0][1] + R[1][0]) / s, (R[0][2] + R[2][0]) / s, (R[2][1] - R[1][2]) / s};
        } else if (R[1][1] > R[2][2]) {
            const float s = sqrtf(1.f + R[1][1] - R[0][0] - R[2][2]) * 2.f;
            q = {(R[0][1] + R[1][0]) / s, 0.25f * s, (R[1][2] + R[2][1]) / s, (R[0][2] - R[2][0]) / s};
        } else {
            const float s = sqrtf(1.f + R[2][2] - R[0][0] - R[1][1]) * 2.f;
            q = {(R[0][2] + R[2][0]) / s, (R[1][2] + R[2][1]) / s, 0.25f * s, (R[1][0] - R[0][1]) / s};
        }
        return QuatNormalize(q);
    }

    /// @}

    /// @name Translation / rotation / scale
    /// @{

    /// Builds a row-vector matrix from translation, rotation and scale: scale
    /// first, then rotate, then translate (glTF's `T * R * S` for column vectors).
    /// @param t Translation. @param q Rotation (unit quaternion). @param s Scale per local axis.
    /// @return The matrix; row i is local axis i times `s[i]`, row 3 the translation.
    inline mat4 ComposeTRS(const vec3& t, const vec4& q, const vec3& s) {
        const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

        // Column-vector rotation R; the row-vector matrix holds its transpose
        const float R[3][3] = {{1.f - 2.f * (yy + zz), 2.f * (xy - wz), 2.f * (xz + wy)},
                               {2.f * (xy + wz), 1.f - 2.f * (xx + zz), 2.f * (yz - wx)},
                               {2.f * (xz - wy), 2.f * (yz + wx), 1.f - 2.f * (xx + yy)}};
        const float scale[3] = {s.x, s.y, s.z};

        mat4 m = {};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m.m[r][c] = R[c][r] * scale[r];
        m.m[3][0] = t.x;
        m.m[3][1] = t.y;
        m.m[3][2] = t.z;
        m.m[3][3] = 1.f;
        return m;
    }

    /// Splits a row-vector matrix into translation, rotation and scale: the inverse of ComposeTRS().
    ///
    /// Shear can't be represented and is lost. A mirrored matrix gets a
    /// negative X scale and a proper rotation.
    /// @param m The matrix.
    /// @param[out] t Receives the translation.
    /// @param[out] q Receives the rotation (unit quaternion).
    /// @param[out] s Receives the scale.
    inline void DecomposeTRSQuat(const mat4& m, vec3* t, vec4* q, vec3* s) {
        *t = {m.m[3][0], m.m[3][1], m.m[3][2]};
        float scale[3];
        for (int r = 0; r < 3; ++r) scale[r] = sqrtf(m.m[r][0] * m.m[r][0] + m.m[r][1] * m.m[r][1] + m.m[r][2] * m.m[r][2]);
        const float det = m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1]) -
                          m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0]) +
                          m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
        if (det < 0.f) scale[0] = -scale[0];

        float R[3][3]; // column-vector rotation: R[c][r] = m[r][c] / scale[r]
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                R[c][r] = scale[r] != 0.f ? m.m[r][c] / scale[r] : (r == c ? 1.f : 0.f);
        *q = QuatFromRotation(R);
        *s = {scale[0], scale[1], scale[2]};
    }

    /// @param p Point. @param m Row-vector matrix. @return `p * m` (w = 1).
    inline vec3 TransformPoint(const vec3& p, const mat4& m) {
        return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
                p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
                p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
    }

    /// @}
}