#pragma once

#include "math.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>

// ── GPU constants ──────────────────────────────────────────────────────────
// The C++ side of the mesh shader's constant buffers (mesh_shader.hlsl).
// Every field sits at the offset HLSL's cbuffer packing gives it: matrices
// are whole 16-byte registers and nothing straddles a register. The
// static_asserts below and engine.tests (test_gpu_constants.cpp) guard that;
// change both files together.
//
//   b0  FrameConstants  once per view (written at the view's first draw after
//                       BeginView / SetCamera)
//   b1  DrawConstants   once per draw
//
// Lighting (roadmap) appends its fields to FrameConstants: the directional
// light, ambient, exposure, the point-light count and the view mode.

namespace nox::render {

    struct alignas(16) FrameConstants {
        mat4  view;           // row-major, like every engine matrix
        mat4  proj;
        mat4  viewProj;       // view * proj, so the VS does one transform for the camera
        vec3  cameraPosition; // world space
        float pad0;
    };

    struct alignas(16) DrawConstants {
        mat4     world;
        // Inverse-transpose of world's upper 3x3, in the upper 3x3 of a full
        // matrix (the rest is identity). A float4x4 instead of HLSL's float3x3:
        // a float3x3 cbuffer member is 44 bytes and the next field would be
        // packed into its last register, a layout easy to get wrong on the CPU.
        mat4     normalMatrix;
        uint32_t tint;        // packed RGBA8, R in the low byte (Math::PackRGBA)
        uint32_t pad[3];
    };

    static_assert(sizeof(vec3) == 12, "vec3 must be tightly packed for the cbuffer layout");
    static_assert(sizeof(mat4) == 64, "mat4 must be 16 floats");

    static_assert(offsetof(FrameConstants, view) == 0);
    static_assert(offsetof(FrameConstants, proj) == 64);
    static_assert(offsetof(FrameConstants, viewProj) == 128);
    static_assert(offsetof(FrameConstants, cameraPosition) == 192);
    static_assert(sizeof(FrameConstants) == 208);

    static_assert(offsetof(DrawConstants, world) == 0);
    static_assert(offsetof(DrawConstants, normalMatrix) == 64);
    static_assert(offsetof(DrawConstants, tint) == 128);
    static_assert(sizeof(DrawConstants) == 144);

    /// Frame constants for a camera. The camera position is the translation
    /// row of the inverse view matrix.
    inline FrameConstants MakeFrameConstants(const mat4& view, const mat4& proj) {
        FrameConstants c = {};
        c.view     = view;
        c.proj     = proj;
        c.viewProj = Math::MatMul(view, proj);

        const mat4 invView = Math::Inverse(view);
        c.cameraPosition   = {invView.m[3][0], invView.m[3][1], invView.m[3][2]};
        return c;
    }

    /// Draw constants for one mesh: its world matrix, the normal matrix
    /// computed from it (one inverse per draw on the CPU, not per vertex) and
    /// the packed tint.
    inline DrawConstants MakeDrawConstants(const mat4& world, const uint32_t tint) {
        DrawConstants c = {};
        c.world = world;

        const mat4 invTrans = Math::Transpose(Math::Inverse(world));
        c.normalMatrix      = Math::Identity();
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col) c.normalMatrix.m[r][col] = invTrans.m[r][col];

        c.tint = tint;
        return c;
    }

} // namespace nox::render