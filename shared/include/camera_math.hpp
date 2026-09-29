#pragma once

#include "math.hpp"
#include "types.hpp"

#include <cmath>

// ── Camera maths for scene cameras ─────────────────────────────────────────
// Turns a camera entity (world transform + CameraDesc) into the row-major
// view / projection matrices IRenderer::SetCamera expects. Header-only, so
// the editor, game.dll and tests share one definition.
//
// Convention — the same as EditorCamera at zero yaw/pitch:
//   the camera looks down the entity's local -Z axis, local +Y is up,
//   local +X is right. Scale in the world matrix is ignored.
//   View space is left-handed with +Z forward (depth), as the projection expects.

namespace CameraMath {

    // View matrix from a camera entity's world matrix (rows 0-2 = local X/Y/Z
    // axes in world space, row 3 = position; vec * mat convention)
    inline mat4 ViewFromWorld(const mat4& world) {
        // Remove scale first. Math::TRS multiplies each COLUMN of the upper 3x3
        // by one scale component (m[i][j] = R[i][j] * scale[j]), so scaling the
        // camera entity would tilt its rows (the local axes). Normalising the
        // columns undoes exactly that, leaving the pure rotation.
        float rotation[3][3];
        for (int c = 0; c < 3; ++c) {
            const float length = sqrtf(world.m[0][c] * world.m[0][c] + world.m[1][c] * world.m[1][c] +
                                       world.m[2][c] * world.m[2][c]);
            const float inv = length > 1e-8f ? 1.f / length : 0.f;
            for (int r = 0; r < 3; ++r) rotation[r][c] = world.m[r][c] * inv;
        }

        const vec3 axisY    = {rotation[1][0], rotation[1][1], rotation[1][2]};
        const vec3 axisZ    = {rotation[2][0], rotation[2][1], rotation[2][2]};
        const vec3 position = {world.m[3][0], world.m[3][1], world.m[3][2]};

        // Orthonormal basis, built like EditorCamera::GetViewMatrix:
        //   f = forward (-Z), r = f x up, u = r x f
        const vec3 f = Math::Normalize(vec3{-axisZ.x, -axisZ.y, -axisZ.z});
        const vec3 r = Math::Normalize(Math::Cross(f, axisY));
        const vec3 u = Math::Cross(r, f);

        mat4 view = {};
        view.m[0][0] = r.x; view.m[0][1] = u.x; view.m[0][2] = f.x; view.m[0][3] = 0.f;
        view.m[1][0] = r.y; view.m[1][1] = u.y; view.m[1][2] = f.y; view.m[1][3] = 0.f;
        view.m[2][0] = r.z; view.m[2][1] = u.z; view.m[2][2] = f.z; view.m[2][3] = 0.f;
        view.m[3][0] = -Math::Dot(r, position);
        view.m[3][1] = -Math::Dot(u, position);
        view.m[3][2] = -Math::Dot(f, position);
        view.m[3][3] = 1.f;
        return view;
    }

    // Row-major D3D perspective (depth range [0,1]), identical to
    // EditorCamera::GetProjMatrix
    inline mat4 Perspective(const float aspectRatio, const float fovYDegrees, const float nearPlane,
                            const float farPlane) {
        const float yScale = 1.f / tanf(fovYDegrees * Math::TO_RAD * 0.5f);
        const float xScale = yScale / (aspectRatio > 0.f ? aspectRatio : 1.f);

        mat4 proj = {};
        proj.m[0][0] = xScale;
        proj.m[1][1] = yScale;
        proj.m[2][2] = farPlane / (farPlane - nearPlane);
        proj.m[3][2] = -nearPlane * farPlane / (farPlane - nearPlane);
        proj.m[2][3] = 1.f;
        proj.m[3][3] = 0.f;
        return proj;
    }

    inline mat4 Projection(const CameraDesc& desc, const float aspectRatio) {
        return Perspective(aspectRatio, desc.fovYDegrees, desc.nearPlane, desc.farPlane);
    }

} // namespace CameraMath