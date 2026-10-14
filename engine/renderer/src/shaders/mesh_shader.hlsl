// -- Bindings ---------------------------------------------------------------
// b0 (slot 0): root CBV - FrameConstants, once per view (gpu_constants.hpp)
// t0 (slot 1): mesh texture SRV - white 1x1 fallback when not bound
// b1 (slot 2): root CBV - DrawConstants, once per draw (gpu_constants.hpp)
// s0          : linear wrap sampler (static)
//
// Both constant buffers live in the renderer's per-frame upload ring. Their
// layout must match gpu_constants.hpp field for field.
//
// Output is LINEAR scene colour into the view's HDR target; the tonemap pass
// (tonemap.hlsl) turns it into display colour. Every colour input is authored
// in sRGB and must be linear before any lighting maths: vertex colours and
// tints (colour pickers) are decoded here, colour textures by their _SRGB view.

#include "color_common.hlsl"

cbuffer Frame : register(b0) {
    row_major float4x4 gView;
    row_major float4x4 gProj;
    row_major float4x4 gViewProj;   // gView * gProj
    float3             gCameraPos;  // world space
    float              gFramePad0;
};

cbuffer Draw : register(b1) {
    row_major float4x4 gWorld;
    // Inverse-transpose of gWorld's upper 3x3 (upper 3x3 of this matrix).
    // Correct for non-uniform scale: for scale diag(2,1,1) the normal tilts
    // away from the stretched axis.
    row_major float4x4 gNormalMat;
    uint               gTintPacked; // RGBA8, R in the low byte
    uint3              gDrawPad;
};

Texture2D    gTexture : register(t0);
SamplerState gSampler : register(s0);

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
    float4 colour : COLOR;      // R8G8B8A8_UNORM unpacked to float4 by D3D
};

struct VSOut {
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 col   : COLOR;       // linear vertex colour * diffuse light
};

VSOut VSMain(VSIn v) {
    const float4 world = mul(float4(v.pos, 1.0f), gWorld);

    // Fixed light until Lighting step 5 replaces it with the light loop
    const float3 lightDir = normalize(float3(0.5f, 1.0f, -0.5f));
    const float3 n        = normalize(mul(v.normal, (float3x3)gNormalMat));
    const float  ndotl    = saturate(dot(n, lightDir));
    const float  light    = 0.2f + 0.8f * ndotl;

    VSOut o;
    o.pos = mul(world, gViewProj);
    o.uv  = v.uv;
    o.col = float4(SrgbToLinear(v.colour.rgb) * light, v.colour.a);
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    // Unpack RGBA8 tint - shift and normalise each channel
    float4 tint;
    tint.r = ((gTintPacked >> 0)  & 0xFF) / 255.0f;
    tint.g = ((gTintPacked >> 8)  & 0xFF) / 255.0f;
    tint.b = ((gTintPacked >> 16) & 0xFF) / 255.0f;
    tint.a = ((gTintPacked >> 24) & 0xFF) / 255.0f;
    tint.rgb = SrgbToLinear(tint.rgb);

    // Already linear: colour textures have _SRGB views, so the sampler decodes
    // (and filters in linear space); data textures are stored linear
    const float4 texSample = gTexture.Sample(gSampler, v.uv);

    return texSample * v.col * tint;
}
