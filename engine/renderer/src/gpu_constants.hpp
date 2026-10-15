#pragma once

#include "lighting.hpp"
#include "lighting_math.hpp"
#include "light_culling.hpp"
#include "math.hpp"
#include "types.hpp"

#include <cmath>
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
//   t1  GpuPointLight[] once per view, next to its FrameConstants (a root
//                       SRV on a StructuredBuffer, straight into the ring)
//
// Every colour here is already linear and multiplied by its intensity: the
// sRGB decode happens once per view on the CPU, not per pixel. Exposure is
// not here: it belongs to the tonemap pass.

namespace nox::render {

    struct alignas(16) FrameConstants {
        mat4  view;           // row-major, like every engine matrix
        mat4  proj;
        mat4  viewProj;       // view * proj, so the VS does one transform for the camera
        vec3     cameraPosition;  // world space
        uint32_t pointLightCount; // entries in t1 the shader reads (<= kMaxPointLightsPerView)

        // Directional light: unit vector from a surface TOWARDS the light (the
        // opposite of the way it travels). Colour 0 when there is none.
        vec3     lightDirection;
        uint32_t viewMode; // ViewMode (view_mode.hpp): Lit, Unlit, LightingOnly, Normals
        vec3  lightColor;
        float pad2;

        // Hemisphere ambient, colour times ambient intensity
        vec3  ambientSky;
        float pad3;
        vec3  ambientGround;
        float pad4;
    };

    // One entry of the point-light StructuredBuffer (t1). 32 bytes: float4
    // aligned, so the HLSL struct reads the same bytes on every driver.
    struct GpuPointLight {
        vec3  position;  // world space
        float range;     // metres; nothing beyond it
        vec3  color;     // linear, times intensity
        float pad;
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
    static_assert(offsetof(FrameConstants, pointLightCount) == 204);
    static_assert(offsetof(FrameConstants, lightDirection) == 208);
    static_assert(offsetof(FrameConstants, viewMode) == 220);
    static_assert(offsetof(FrameConstants, lightColor) == 224);
    static_assert(offsetof(FrameConstants, ambientSky) == 240);
    static_assert(offsetof(FrameConstants, ambientGround) == 256);
    static_assert(sizeof(FrameConstants) == 272);

    static_assert(offsetof(GpuPointLight, color) == 16);
    static_assert(sizeof(GpuPointLight) == 32);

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

    /// A light multiplier as the shader may use it: negative and NaN become 0.
    inline float SafeIntensity(const float intensity) { return intensity > 0.f ? intensity : 0.f; }

    /// Fills the lighting fields of @p c from @p lighting (pointLightCount
    /// stays as it is: see BuildPointLights).
    inline void ApplyLighting(FrameConstants& c, const SceneLighting& lighting) {
        if (lighting.hasDirectional) {
            // Towards the light; a zero direction lights nothing rather than NaN
            const vec3& d   = lighting.directionalDirection;
            const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (len > 1e-6f) {
                c.lightDirection = {-d.x / len, -d.y / len, -d.z / len};
                c.lightColor =
                    PackedSrgbToLinear(lighting.directionalColor, SafeIntensity(lighting.directionalIntensity));
            } else {
                c.lightDirection = {0.f, 1.f, 0.f};
                c.lightColor     = {};
            }
        } else {
            c.lightDirection = {0.f, 1.f, 0.f};
            c.lightColor     = {};
        }

        const float ambient = SafeIntensity(lighting.ambientIntensity);
        c.ambientSky        = PackedSrgbToLinear(lighting.skyColor, ambient);
        c.ambientGround     = PackedSrgbToLinear(lighting.groundColor, ambient);
    }

    /// The point lights one view uses, in the GPU layout: culled against
    /// @p c's frustum, the nearest kMaxPointLightsPerView when there are
    /// more (SelectPointLights). Writes c.pointLightCount too.
    /// @param out At least kMaxPointLightsPerView entries.
    /// @return The number written.
    inline uint32_t BuildPointLights(FrameConstants& c, const SceneLighting& lighting, GpuPointLight* out) {
        c.pointLightCount = 0;
        if (!out || !lighting.pointLights || lighting.pointLightCount == 0) return 0;

        PointLight selected[kMaxPointLightsPerView];
        const uint32_t count = SelectPointLights(lighting.pointLights, lighting.pointLightCount, c.viewProj,
                                                 c.cameraPosition, kMaxPointLightsPerView, selected);
        for (uint32_t i = 0; i < count; ++i) {
            out[i]          = {};
            out[i].position = selected[i].position;
            out[i].range    = selected[i].range;
            out[i].color    = PackedSrgbToLinear(selected[i].color, SafeIntensity(selected[i].intensity));
        }
        c.pointLightCount = count;
        return count;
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