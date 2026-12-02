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
//   b1  DrawConstants   once per draw: transform and material factors
//   t5  GpuPointLight[] once per view, next to its FrameConstants (a root
//                       SRV on a StructuredBuffer, straight into the ring)
//   t0-t4               the material's textures (descriptor tables)
//
// Every lighting colour here is already linear and multiplied by its
// intensity: the sRGB decode happens once per view on the CPU, not per pixel.
// Material colours stay packed sRGB (one uint each) and are decoded in the
// shader, like the tint always was. Exposure is not here: it belongs to the
// tonemap pass.

namespace nox::render {

    struct alignas(16) FrameConstants {
        mat4  view;           // row-major, like every engine matrix
        mat4  proj;
        mat4  viewProj;       // view * proj, so the VS does one transform for the camera
        vec3     cameraPosition;  // world space
        uint32_t pointLightCount; // entries in t5 the shader reads (<= kMaxPointLightsPerView)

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

    // One entry of the point-light StructuredBuffer (t5). 32 bytes: float4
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

        // Material (PBR step 3): four 4-byte fields per 16-byte register
        uint32_t tint;              // base colour factor, packed RGBA8, R in the low byte (Math::PackRGBA)
        uint32_t emissive;          // packed RGBA8, sRGB
        float    metallic;          // 0-1
        float    roughness;         // 0-1, perceptual

        float    normalStrength;    // 0 or more
        float    occlusionStrength; // 0-1
        float    emissiveIntensity; // 0 or more
        float    alphaCutoff;       // 0-1, Mask only

        uint32_t alphaMode;         // MaterialAlphaMode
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
    static_assert(offsetof(DrawConstants, emissive) == 132);
    static_assert(offsetof(DrawConstants, metallic) == 136);
    static_assert(offsetof(DrawConstants, roughness) == 140);
    static_assert(offsetof(DrawConstants, normalStrength) == 144);
    static_assert(offsetof(DrawConstants, occlusionStrength) == 148);
    static_assert(offsetof(DrawConstants, emissiveIntensity) == 152);
    static_assert(offsetof(DrawConstants, alphaCutoff) == 156);
    static_assert(offsetof(DrawConstants, alphaMode) == 160);
    static_assert(sizeof(DrawConstants) == 176);
    static_assert(sizeof(DrawConstants) <= 256, "every draw takes one 256-byte CBV slot");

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

    /// A material factor as the shader may use it: NaN becomes @p fallback,
    /// and the value is clamped to [lo, hi]. The registry and editor already
    /// keep materials valid; this keeps a bad value from reaching a pixel.
    inline float SafeFactor(const float value, const float lo, const float hi, const float fallback) {
        if (!(value == value)) return fallback;
        return value < lo ? lo : (value > hi ? hi : value);
    }

    /// Draw constants for one mesh: its world matrix, the normal matrix
    /// computed from it (one inverse per draw on the CPU, not per vertex) and
    /// the material's factors (its textures are bound separately).
    inline DrawConstants MakeDrawConstants(const mat4& world, const Material& material) {
        DrawConstants c = {};
        c.world = world;

        const mat4 invTrans = Math::Transpose(Math::Inverse(world));
        c.normalMatrix      = Math::Identity();
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col) c.normalMatrix.m[r][col] = invTrans.m[r][col];

        c.tint              = material.tint;
        c.emissive          = material.emissive;
        c.metallic          = SafeFactor(material.metallic, 0.f, 1.f, 0.f);
        c.roughness         = SafeFactor(material.roughness, 0.f, 1.f, 0.5f);
        c.normalStrength    = SafeFactor(material.normalStrength, 0.f, 1.0e6f, 1.f);
        c.occlusionStrength = SafeFactor(material.occlusionStrength, 0.f, 1.f, 1.f);
        c.emissiveIntensity = SafeFactor(material.emissiveIntensity, 0.f, 1.0e6f, 0.f);
        c.alphaCutoff       = SafeFactor(material.alphaCutoff, 0.f, 1.f, 0.5f);
        c.alphaMode         = static_cast<uint32_t>(material.alphaMode) < MATERIAL_ALPHA_MODE_COUNT
                                  ? static_cast<uint32_t>(material.alphaMode)
                                  : static_cast<uint32_t>(MaterialAlphaMode::Opaque);
        return c;
    }

    /// The two mesh pipelines (PBR steps 6 and 7). The Masked one runs the
    /// alpha test (`clip()` in mesh_shader.hlsl, built with NOX_ALPHA_MASK);
    /// the Opaque one has no clip at all, so the GPU keeps early depth
    /// testing for every opaque draw.
    enum class MeshPipeline : uint32_t { Opaque, Masked };

    /// Which pipeline draws a material. An alpha mode out of range is Opaque,
    /// as in MakeDrawConstants.
    inline MeshPipeline MeshPipelineFor(const MaterialAlphaMode mode) {
        return mode == MaterialAlphaMode::Mask ? MeshPipeline::Masked : MeshPipeline::Opaque;
    }

    // ── Depth prepass (roadmap: Depth prepass, step 2) ─────────────────────

    /// The depth-only pipelines. Opaque has no pixel shader at all; Masked
    /// runs PSDepthMask, which clips a Mask material's cut-out pixels so they
    /// write no depth.
    enum class DepthPipeline : uint32_t { Opaque, Masked };

    /// Which depth-only pipeline a material takes in the prepass. An alpha
    /// mode out of range is Opaque, as everywhere else.
    inline DepthPipeline DepthPipelineFor(const MaterialAlphaMode mode) {
        return mode == MaterialAlphaMode::Mask ? DepthPipeline::Masked : DepthPipeline::Opaque;
    }

    /// The shading pipelines. Opaque and Masked are the single-pass ones
    /// (MeshPipeline: depth LESS_EQUAL with write). Equal shades after the
    /// prepass: PSMain without the clip, depth EQUAL, no depth write.
    enum class ShadingPipeline : uint32_t { Opaque, Masked, Equal };

    /// Which shading pipeline a material takes. With the prepass every
    /// material is Equal, Mask included: its cut-out pixels wrote no depth,
    /// so they already fail EQUAL and need no clip (which keeps early-Z).
    /// Without it, MeshPipelineFor decides, as before the prepass existed.
    inline ShadingPipeline ShadingPipelineFor(const MaterialAlphaMode mode, const bool prepass) {
        if (prepass) return ShadingPipeline::Equal;
        return MeshPipelineFor(mode) == MeshPipeline::Masked ? ShadingPipeline::Masked : ShadingPipeline::Opaque;
    }

    /// Draw constants with the default material and this tint: for passes
    /// that don't shade (the outline masks) and for older call sites.
    inline DrawConstants MakeDrawConstants(const mat4& world, const uint32_t tint) {
        Material material;
        material.tint = tint;
        return MakeDrawConstants(world, material);
    }

} // namespace nox::render