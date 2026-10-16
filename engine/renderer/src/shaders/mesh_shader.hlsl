// -- Bindings ---------------------------------------------------------------
// b0 (slot 0): root CBV - FrameConstants, once per view (gpu_constants.hpp)
// b1 (slot 2): root CBV - DrawConstants, once per draw (gpu_constants.hpp)
// t0 (slot 1): base colour texture        - white 1x1 when the material has none
// t1 (slot 4): metallic-roughness texture - white
// t2 (slot 5): normal map                 - flat (0.5, 0.5, 1)
// t3 (slot 6): occlusion texture          - white
// t4 (slot 7): emissive texture           - white
// t5 (slot 3): root SRV - the view's point lights (GpuPointLight[])
// s0          : anisotropic wrap sampler (static)
//
// The constant buffers and the light list live in the renderer's per-frame
// upload ring. Their layout must match gpu_constants.hpp field for field.
//
// PBR step 3b: every material slot and factor is bound, but only the base
// colour is used yet, so the image is the same as before. GGX shading,
// normal mapping, occlusion and emission arrive in step 4.
//
// Output is LINEAR scene colour into the view's HDR target; the tonemap pass
// (tonemap.hlsl) turns it into display colour. Every colour input is authored
// in sRGB and must be linear before any lighting maths: vertex colours and
// tints (colour pickers) are decoded here, colour textures by their _SRGB
// view, light and ambient colours on the CPU.
//
// Lighting is per pixel: plain forward, one directional light, up to 64
// point lights (light_culling.hpp), hemisphere ambient. The maths is in
// lighting_common.hlsl.
//
// Debug view modes (gViewMode, set per view): 0 Lit, 1 Unlit (albedo),
// 2 Lighting only (albedo = white), 3 Normals (n * 0.5 + 0.5). Unlit and
// Normals skip the tonemap's exposure and ACES, so they are written here in
// linear form of the exact colour the pass will sRGB-encode back.

#include "color_common.hlsl"
#include "lighting_common.hlsl"

cbuffer Frame : register(b0) {
    row_major float4x4 gView;
    row_major float4x4 gProj;
    row_major float4x4 gViewProj;      // gView * gProj
    float3             gCameraPos;     // world space
    uint               gPointLightCount;

    float3             gLightDir;      // towards the directional light, unit
    uint               gViewMode;      // ViewMode (view_mode.hpp)
    float3             gLightColor;    // linear * intensity; 0 = no light
    float              gFramePad2;

    float3             gAmbientSky;    // linear * ambient intensity
    float              gFramePad3;
    float3             gAmbientGround;
    float              gFramePad4;
};

cbuffer Draw : register(b1) {
    row_major float4x4 gWorld;
    // Inverse-transpose of gWorld's upper 3x3 (upper 3x3 of this matrix).
    // Correct for non-uniform scale: for scale diag(2,1,1) the normal tilts
    // away from the stretched axis.
    row_major float4x4 gNormalMat;

    // Material factors (MaterialData, nox_mat.hpp)
    uint               gTintPacked;        // base colour factor, RGBA8 sRGB, R in the low byte
    uint               gEmissivePacked;    // RGBA8 sRGB
    float              gMetallic;
    float              gRoughness;

    float              gNormalStrength;
    float              gOcclusionStrength;
    float              gEmissiveIntensity;
    float              gAlphaCutoff;

    uint               gAlphaMode;         // 0 Opaque, 1 Mask
    uint3              gDrawPad;
};

struct PointLight {
    float3 position;
    float  range;
    float3 color;   // linear * intensity
    float  pad;
};

Texture2D                    gBaseColorTex         : register(t0);
Texture2D                    gMetallicRoughnessTex : register(t1);
Texture2D                    gNormalTex            : register(t2);
Texture2D                    gOcclusionTex         : register(t3);
Texture2D                    gEmissiveTex          : register(t4);
StructuredBuffer<PointLight> gPointLights          : register(t5);
SamplerState                 gSampler              : register(s0);

struct VSIn {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 colour  : COLOR;      // R8G8B8A8_UNORM unpacked to float4 by D3D
    float4 tangent : TANGENT;    // xyz along +U, w handedness; read from step 4 on
};

struct VSOut {
    float4 pos      : SV_POSITION;
    float3 worldPos : POSITION1;
    float3 normal   : NORMAL;   // world space, not normalised (interpolated)
    float2 uv       : TEXCOORD0;
    float4 col      : COLOR;    // linear vertex colour
};

// RGBA8 packed (R in the low byte) to float4, rgb still sRGB
float4 UnpackRgba8(uint packed) {
    return float4((packed >> 0) & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, (packed >> 24) & 0xFF) / 255.0f;
}

VSOut VSMain(VSIn v) {
    const float4 world = mul(float4(v.pos, 1.0f), gWorld);

    VSOut o;
    o.pos      = mul(world, gViewProj);
    o.worldPos = world.xyz;
    o.normal   = mul(v.normal, (float3x3)gNormalMat);
    o.uv       = v.uv;
    o.col      = float4(SrgbToLinear(v.colour.rgb), v.colour.a);
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    float4 tint = UnpackRgba8(gTintPacked);
    tint.rgb    = SrgbToLinear(tint.rgb);

    // Already linear: colour textures have _SRGB views, so the sampler decodes
    // (and filters in linear space); data textures are stored linear
    const float4 texSample = gBaseColorTex.Sample(gSampler, v.uv);
    float4       albedo    = texSample * v.col * tint;

    // A degenerate normal (zero-area or bad data) gets the ambient only
    const float  nLenSq = dot(v.normal, v.normal);
    const float3 n      = nLenSq > 1e-12 ? v.normal * rsqrt(nLenSq) : float3(0.0, 1.0, 0.0);

    if (gViewMode == 1) return albedo;                                     // Unlit
    if (gViewMode == 3) return float4(SrgbToLinear(n * 0.5 + 0.5), 1.0);   // Normals
    if (gViewMode == 2) albedo.rgb = float3(1.0, 1.0, 1.0);                // Lighting only
    const float3 toEye  = gCameraPos - v.worldPos;
    const float3 view   = toEye * rsqrt(max(dot(toEye, toEye), 1e-12));

    float3 lit = HemisphereAmbient(n, gAmbientSky, gAmbientGround) * albedo.rgb;

    // Directional light (colour 0 when the scene has none)
    lit += Brdf(n, view, gLightDir, albedo.rgb) * gLightColor;

    // Point lights, culled and capped on the CPU
    [loop] for (uint i = 0; i < gPointLightCount; ++i) {
        const PointLight light = gPointLights[i];
        const float3 toLight   = light.position - v.worldPos;
        const float  distSq    = dot(toLight, toLight);
        if (distSq >= light.range * light.range) continue;

        const float  dist = sqrt(distSq);
        const float3 l    = dist > 1e-6 ? toLight / dist : n;
        lit += Brdf(n, view, l, albedo.rgb) * light.color * PointLightFalloff(dist, light.range);
    }

    return float4(lit, albedo.a);
}
