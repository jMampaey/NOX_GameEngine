// -- Bindings ---------------------------------------------------------------
// b0 (slot 0): root CBV - FrameConstants, once per view (gpu_constants.hpp)
// b1 (slot 2): root CBV - DrawConstants, once per draw (gpu_constants.hpp)
// b2 (slot 8): root CBV - ShadowConstants, once per view (shadow_constants.hpp)
// t0 (slot 1): base colour texture        - white 1x1 when the material has none
// t1 (slot 4): metallic-roughness texture - white
// t2 (slot 5): normal map                 - flat (0.5, 0.5, 1)
// t3 (slot 6): occlusion texture          - white
// t4 (slot 7): emissive texture           - white
// t5 (slot 3): root SRV - the view's point lights (GpuPointLight[])
// t6 (slot 9): the directional light's shadow map array (one slice per cascade)
// t7 (slot 10): root SRV - a skinned draw's joint matrices (NOX_SKINNED only)
// b3 (slot 11): root CBV - EnvironmentConstants, once per view (environment_constants.hpp)
// t8 (slot 12): the environment's prefiltered cube - a null cube without one
// t9 (slot 13): the BRDF LUT (scale, bias), N.V across, roughness down
// s2          : trilinear clamp sampler for t8 and t9 (static)
// s0          : anisotropic wrap sampler (static)
// s1          : comparison sampler for t6 (static: linear, LESS_EQUAL, border = lit)
//
// The constant buffers, the light list and the joint matrices live in the
// renderer's per-frame upload ring. Their layout must match gpu_constants.hpp
// and shadow_constants.hpp field for field. b2 and t6 are read by PSMain
// only: the depth, shadow and outline pipelines never touch them.
//
// Skeletal animation step 4: VSMain built with NOX_SKINNED reads a second
// vertex stream (4 joint indices + 4 unorm8 weights, NoxSkinVertex) and
// moves position, normal and tangent by the weighted joint matrices (t7,
// `inverseBind * model`, row-major) before the world matrix. Every skinned
// pipeline uses that one build, so the prepass, shading and shadow passes
// see bit-identical positions, as the static ones do.
//
// PBR step 4: metallic-roughness GGX shading (lighting_common.hlsl),
// tangent-space normal maps, occlusion on the ambient term, emission.
// PBR step 6: alpha mask - a Mask material discards pixels whose alpha
// (base colour texture * vertex colour * tint) is below gAlphaCutoff, in
// every view mode. PSMain only contains the clip when built with
// NOX_ALPHA_MASK (the renderer's Masked pipeline): a pixel shader with clip()
// can cost early depth testing, so opaque draws use a build without it.
// PSMask, the selection outline's mask shader, always clips, so the outline
// follows the cut-out shape.
//
// Depth prepass: PSDepthMask is the masked depth-only shader (the alpha clip
// and nothing else); opaque draws have no pixel shader in the prepass. After
// it, every material shades with PSMain WITHOUT the clip and depth EQUAL: a
// cut-out pixel wrote no depth, so it fails EQUAL by itself. VSMain must give
// bit-identical positions in every pipeline that uses it, hence `precise`.
// The shadow pass uses VSMain and PSDepthMask too (with a cascade's matrix as
// gViewProj), so alpha-masked casters cast cut-out shadows.
//
// PBR step 5: ambient specular - the hemisphere seen along the reflection,
// times the environment BRDF - so metals are lit by the ambient too.
//
// Shadows step 4: the directional light is multiplied by ShadowFactor -
// cascaded shadow maps with PCF, a blend band between cascades and a fade at
// the shadow distance. Ambient and point lights are never shadowed. The
// cascade choice, blend and fade mirror cascade_math.cpp (SelectCascade,
// CascadeBlendWeight, ShadowFadeOut), the lookup position shadow_constants.hpp.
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
// Texture channels (glTF): metallic-roughness - roughness G, metallic B;
// occlusion - R (so one ORM texture can fill both slots); normal map -
// tangent space, +Y.
//
// Debug view modes (gViewMode, set per view, view_mode.hpp): 0 Lit,
// 1 Base Colour (albedo), 2 Lighting only (albedo = white), 3 Normals (the
// shading normal, normal map included, n * 0.5 + 0.5), 4 Roughness,
// 5 Metallic, 6 Ambient Occlusion (each as grey: the value 0-1 is the shade
// on screen), 7 Shadow Cascades (the cascade's colour - red, green, blue,
// yellow; grey without one - darkened where the pixel is in shadow; Shadows
// step 5). Every mode but Lit and Lighting only skips the tonemap's
// exposure and ACES, so they are written here in linear form of the exact
// colour the pass will sRGB-encode back.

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

// Shadows step 4 (shadow_constants.hpp). gCascades[i]: x = split far (view
// depth), y = where its blend band starts, z = world units per texel
cbuffer Shadow : register(b2) {
    row_major float4x4 gCascadeViewProj[4];
    float4             gCascades[4];
    uint               gCascadeCount;      // 0: no shadows in this view
    uint               gShadowFilterRadius; // PCF taps per side = 2 * radius + 1
    float              gShadowDepthBias;   // texels towards the light
    float              gShadowNormalBias;  // texels along the normal
    float              gShadowMapTexel;    // 1 / resolution
    float3             gShadowPad;
};


// HDR environment maps, step 3b (environment_constants.hpp). gEnvSh[i].rgb:
// SH9 irradiance coefficient i. gHasEnvironment 0: the hemisphere (gAmbientSky
// / gAmbientGround), exactly as before
cbuffer Environment : register(b3) {
    float4 gEnvSh[9];
    uint   gHasEnvironment;
    float  gEnvMaxLod;      // the cube's last mip: roughness 1
    float  gEnvIntensity;
    float  gEnvPad0;
    float  gEnvRotCos;      // the map's turn around +Y
    float  gEnvRotSin;
    float2 gEnvPad1;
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
Texture2DArray<float>        gShadowMap            : register(t6);
SamplerState                 gSampler              : register(s0);
SamplerComparisonState       gShadowSampler        : register(s1);
TextureCube                  gEnvironment          : register(t8);
Texture2D<float2>            gBrdfLut              : register(t9);
SamplerState                 gEnvSampler           : register(s2);

#if NOX_SKINNED
// One skinning matrix (inverseBind * model), row-major like every matrix the
// CPU writes; the struct carries the layout qualifier into the buffer
struct Joint {
    row_major float4x4 m;
};
StructuredBuffer<Joint> gJoints : register(t7);
#endif

struct VSIn {
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 colour  : COLOR;      // R8G8B8A8_UNORM unpacked to float4 by D3D
    float4 tangent : TANGENT;    // xyz along +U, w handedness (bitangent sign)
#if NOX_SKINNED
    uint4  joints  : BLENDINDICES; // vertex buffer 1, R8G8B8A8_UINT
    float4 weights : BLENDWEIGHT;  // vertex buffer 1, R8G8B8A8_UNORM; sum to 1
#endif
};

struct VSOut {
    float4 pos      : SV_POSITION;
    float3 worldPos : POSITION1;
    float3 normal   : NORMAL;   // world space, not normalised (interpolated)
    float2 uv       : TEXCOORD0;
    float4 col      : COLOR;    // linear vertex colour
    float4 tangent  : TANGENT;  // xyz world space (not normalised), w bitangent sign
};

// RGBA8 packed (R in the low byte) to float4, rgb still sRGB
float4 UnpackRgba8(uint packed) {
    return float4((packed >> 0) & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, (packed >> 24) & 0xFF) / 255.0f;
}

// Alpha mask (PBR step 6): discard the pixel when a Mask material's alpha is
// below the cutoff. Opaque materials ignore alpha
void AlphaMaskClip(float alpha) {
    if (gAlphaMode == 1) clip(alpha - gAlphaCutoff);
}

// -- Shadows (step 4) --------------------------------------------------------

// The position a pixel looks up in cascade c: moved towards the light and
// along the geometric normal, each in that cascade's texels
// (shadow_constants.hpp: ShadowLookupPosition)
float3 ShadowLookupPosition(float3 worldPos, float3 nGeom, uint c) {
    const float texel = gCascades[c].z;
    return worldPos + gLightDir * (gShadowDepthBias * texel) + nGeom * (gShadowNormalBias * texel);
}

// 1 = lit, 0 = in shadow, for cascade c. Each tap is a hardware 2x2
// comparison (bilinear PCF); the kernel adds (2r + 1)^2 of them
float SampleCascade(uint c, float3 worldPos, float3 nGeom) {
    const float4 clipPos = mul(float4(ShadowLookupPosition(worldPos, nGeom, c), 1.0), gCascadeViewProj[c]);
    const float2 uv      = clipPos.xy * float2(0.5, -0.5) + 0.5;
    // Orthographic: w is 1. Past the far side (can't happen for a receiver
    // inside the cascade) compares as "at the far side"
    const float  depth   = saturate(clipPos.z);

    const int r   = (int) min(gShadowFilterRadius, 2u);
    float     sum = 0.0;
    [loop] for (int y = -r; y <= r; ++y) {
        [loop] for (int x = -r; x <= r; ++x) {
            const float2 offset = float2(x, y) * gShadowMapTexel;
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(uv + offset, c), depth);
        }
    }
    const float taps = (float) ((2 * r + 1) * (2 * r + 1));
    return sum / taps;
}

// View depth (view space +Z forward), as the cascades' splits
float ShadowViewDepth(float3 worldPos) {
    return mul(float4(worldPos, 1.0), gView).z;
}

// The first cascade that reaches this depth (cascade_math.cpp: SelectCascade);
// gCascadeCount when none does (past the shadow distance, or no shadows)
uint SelectShadowCascade(float viewDepth) {
    [loop] for (uint i = 0; i < gCascadeCount; ++i) {
        if (viewDepth <= gCascades[i].x) return i;
    }
    return gCascadeCount;
}

// How much of the directional light reaches this pixel: 1 = all of it
float ShadowFactor(float3 worldPos, float3 nGeom) {
    if (gCascadeCount == 0) return 1.0;

    const float viewDepth = ShadowViewDepth(worldPos);
    const uint  c         = SelectShadowCascade(viewDepth);
    if (c >= gCascadeCount) return 1.0; // past the shadow distance

    float lit = SampleCascade(c, worldPos, nGeom);

    // The far end of a cascade blends into the next one (CascadeBlendWeight)
    if (c + 1 < gCascadeCount) {
        const float bandStart = gCascades[c].y;
        const float bandSize  = max(gCascades[c].x - bandStart, 1e-6);
        const float w         = saturate((viewDepth - bandStart) / bandSize);
        if (w > 0.0) lit = lerp(lit, SampleCascade(c + 1, worldPos, nGeom), w);
    }

    // The last cascade fades shadows out instead of ending in a line (ShadowFadeOut)
    const uint  last     = gCascadeCount - 1;
    const float fadeSize = max(gCascades[last].x - gCascades[last].y, 1e-6);
    const float fade     = 1.0 - saturate((viewDepth - gCascades[last].y) / fadeSize);
    return lerp(1.0, lit, fade);
}

// View mode 7 (Shadow Cascades): the cascade's colour, at a quarter
// brightness where the pixel is fully in shadow. Grey without a cascade, so
// "no shadows here" (past the distance, shadows off, no light) is obvious.
// Returned in linear form: the mode skips the tonemap, which only encodes sRGB
float4 ShadowCascadeDebugColor(float3 worldPos, float3 nGeom) {
    static const float3 kCascadeColors[4] = {
        float3(1.0, 0.25, 0.25), // 0: red
        float3(0.3, 1.0, 0.3),   // 1: green
        float3(0.3, 0.5, 1.0),   // 2: blue
        float3(1.0, 0.9, 0.25),  // 3: yellow
    };
    const uint c = gCascadeCount > 0 ? SelectShadowCascade(ShadowViewDepth(worldPos)) : 0;
    if (gCascadeCount == 0 || c >= gCascadeCount) return float4(SrgbToLinear(float3(0.5, 0.5, 0.5)), 1.0);

    const float lit = ShadowFactor(worldPos, nGeom);
    return float4(SrgbToLinear(kCascadeColors[c] * lerp(0.25, 1.0, lit)), 1.0);
}

VSOut VSMain(VSIn v) {
#if NOX_SKINNED
    // Linear blend skinning: the weighted sum of the vertex's joint matrices.
    // Unused slots have weight 0, so they add nothing
    const float4x4 skin = gJoints[v.joints.x].m * v.weights.x + gJoints[v.joints.y].m * v.weights.y +
                          gJoints[v.joints.z].m * v.weights.z + gJoints[v.joints.w].m * v.weights.w;
    precise float4 local      = mul(float4(v.pos, 1.0f), skin);
    const float3   objNormal  = mul(v.normal, (float3x3)skin);
    const float3   objTangent = mul(v.tangent.xyz, (float3x3)skin);
#else
    precise float4 local      = float4(v.pos, 1.0f);
    const float3   objNormal  = v.normal;
    const float3   objTangent = v.tangent.xyz;
#endif

    // precise: the compiler may not reorder or fuse this maths differently
    // per pipeline, so the depth prepass, the shading pass (depth EQUAL) and
    // the outline mask see exactly the same depth
    precise float4 world = mul(local, gWorld);

    VSOut o;
    precise float4 clipPos = mul(world, gViewProj);
    o.pos      = clipPos;
    o.worldPos = world.xyz;
    o.normal   = mul(objNormal, (float3x3)gNormalMat);
    o.uv       = v.uv;
    o.col      = float4(SrgbToLinear(v.colour.rgb), v.colour.a);

    // Tangents follow the surface, so the world matrix itself (not the
    // inverse-transpose). A mirroring transform flips the bitangent.
    const float3x3 world3 = (float3x3)gWorld;
    const float    mirror = determinant(world3) < 0.0 ? -1.0 : 1.0;
    o.tangent             = float4(mul(objTangent, world3), (v.tangent.w < 0.0 ? -1.0 : 1.0) * mirror);
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    float4 tint = UnpackRgba8(gTintPacked);
    tint.rgb    = SrgbToLinear(tint.rgb);

    // Already linear: colour textures have _SRGB views, so the sampler decodes
    // (and filters in linear space); data textures are stored linear
    const float4 texSample = gBaseColorTex.Sample(gSampler, v.uv);
    float4       albedo    = texSample * v.col * tint;
#if NOX_ALPHA_MASK
    AlphaMaskClip(albedo.a);
#endif

    // Metallic (B) and roughness (G), each times its factor
    const float4 mr = gMetallicRoughnessTex.Sample(gSampler, v.uv);
    BrdfSurface  surface;
    surface.metallic  = saturate(gMetallic * mr.b);
    surface.roughness = saturate(gRoughness * mr.g);

    // A degenerate normal (zero-area or bad data) gets the ambient only
    const float  nLenSq = dot(v.normal, v.normal);
    const float3 nGeom  = nLenSq > 1e-12 ? v.normal * rsqrt(nLenSq) : float3(0.0, 1.0, 0.0);

    // Normal map; the default texture is flat, so no branch on "has one"
    const float3 nSample = gNormalTex.Sample(gSampler, v.uv).rgb;
    const float3 n       = PerturbNormal(nGeom, v.tangent.xyz, v.tangent.w, nSample, gNormalStrength);

    // Ambient occlusion: darkens the ambient light only
    const float occlusion = lerp(1.0, gOcclusionTex.Sample(gSampler, v.uv).r, saturate(gOcclusionStrength));

    // Debug view modes. Values (0-1) as grey, in the linear form the tonemap
    // pass encodes back to exactly that shade
    if (gViewMode == 1) return albedo;                                                 // Base colour
    if (gViewMode == 3) return float4(SrgbToLinear(n * 0.5 + 0.5), 1.0);               // Normals
    if (gViewMode == 4) return float4(SrgbToLinear(surface.roughness.xxx), 1.0);       // Roughness
    if (gViewMode == 5) return float4(SrgbToLinear(surface.metallic.xxx), 1.0);        // Metallic
    if (gViewMode == 6) return float4(SrgbToLinear(occlusion.xxx), 1.0);               // Ambient occlusion
    if (gViewMode == 7) return ShadowCascadeDebugColor(v.worldPos, nGeom);             // Shadow cascades
    if (gViewMode == 2) albedo.rgb = float3(1.0, 1.0, 1.0);                            // Lighting only
    surface.albedo = albedo.rgb;

    const float3 toEye = gCameraPos - v.worldPos;
    const float3 view  = toEye * rsqrt(max(dot(toEye, toEye), 1e-12));

    // Ambient: the environment map when the view has one (SH diffuse +
    // prefiltered specular), else hemisphere diffuse + specular; darkened by
    // occlusion either way
    float3 lit = gHasEnvironment != 0
                     ? AmbientLightingIbl(n, view, surface, occlusion, gEnvSh, gEnvRotCos, gEnvRotSin, gEnvironment,
                                          gBrdfLut, gEnvSampler, gEnvMaxLod, gEnvIntensity)
                     : AmbientLighting(n, view, surface, occlusion, gAmbientSky, gAmbientGround);

    // Directional light (colour 0 when the scene has none), shadowed. No
    // shadow lookup for a light that adds nothing (unlit side or no light)
    const float3 sun = Brdf(n, view, gLightDir, surface) * gLightColor;
    if (any(sun > 0.0)) lit += sun * ShadowFactor(v.worldPos, nGeom);

    // Point lights, culled and capped on the CPU
    [loop] for (uint i = 0; i < gPointLightCount; ++i) {
        const PointLight light = gPointLights[i];
        const float3 toLight   = light.position - v.worldPos;
        const float  distSq    = dot(toLight, toLight);
        if (distSq >= light.range * light.range) continue;

        const float  dist = sqrt(distSq);
        const float3 l    = dist > 1e-6 ? toLight / dist : n;
        lit += Brdf(n, view, l, surface) * light.color * PointLightFalloff(dist, light.range);
    }

    // Emission: not lit, not occluded. Skipped in Lighting only.
    if (gViewMode != 2 && gEmissiveIntensity > 0.0) {
        const float3 emissive = SrgbToLinear(UnpackRgba8(gEmissivePacked).rgb);
        lit += gEmissiveTex.Sample(gSampler, v.uv).rgb * emissive * gEmissiveIntensity;
    }

    return float4(lit, albedo.a);
}

// -- Selection outline mask (D3D12Renderer::DrawOutline) ---------------------
// R and G of the outline mask (the PSO's write mask picks which). Same VS and
// constants as the scene pass, so a Mask material's cut-out pixels are left
// out of the outline exactly as they are left out of the scene.
float4 PSMask(VSOut v) : SV_TARGET {
    const float alpha = gBaseColorTex.Sample(gSampler, v.uv).a * v.col.a * UnpackRgba8(gTintPacked).a;
    AlphaMaskClip(alpha);
    return float4(1.0, 1.0, 0.0, 0.0);
}

// -- Depth prepass, masked materials (D3D12Renderer::RecordMeshQueue) --------
// No colour output: only the clip matters, so a cut-out pixel writes no
// depth. The alpha is computed exactly as in PSMain (texture * vertex colour
// * tint alpha; the tint's alpha is not sRGB-decoded there either), so the
// prepass and the single-pass Masked pipeline cut out the same pixels.
// Also the shadow pass's masked casters (D3D12Renderer::RecordShadowPass).
void PSDepthMask(VSOut v) {
    const float alpha = gBaseColorTex.Sample(gSampler, v.uv).a * v.col.a * UnpackRgba8(gTintPacked).a;
    AlphaMaskClip(alpha);
}
