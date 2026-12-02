// -- Sky (HDR environment maps and sky, step 4) ------------------------------
// The environment map behind the scene: one full-screen triangle at the far
// plane, drawn into the view's HDR target after the opaque meshes with depth
// LESS_EQUAL and no depth write, so it only fills pixels no mesh covered.
// Linear colour like the meshes: the tonemap pass treats it the same way.
//
// b0: root CBV - SkyConstants (sky_constants.hpp; SkyDirection there is the
//     CPU copy of PSMain's direction maths)
// t0: the environment's prefiltered cube; mip 0 is the sharp map
// s0: linear clamp (static)

#include "lighting_common.hlsl" // EnvironmentLookupDir

cbuffer Sky : register(b0) {
    row_major float4x4 gInvViewRotProj; // inverse(view without translation * proj)
    float              gRotCos;
    float              gRotSin;
    float              gIntensity;
    float              gSkyPad;
};

TextureCube  gEnvironment : register(t0);
SamplerState gSampler     : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

// Vertices 0, 1, 2 -> a triangle covering the screen: NDC (-1, 1), (3, 1), (-1, -3)
VSOut VSMain(uint id : SV_VertexID) {
    const float2 uv  = float2((id << 1) & 2, id & 2);
    const float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    VSOut o;
    o.pos = float4(ndc, 1.0, 1.0); // the far plane: depth 1
    o.ndc = ndc;
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    const float4 p   = mul(float4(v.ndc, 1.0, 1.0), gInvViewRotProj);
    const float3 dir = normalize(p.xyz / p.w);
    const float3 rgb = gEnvironment.SampleLevel(gSampler, EnvironmentLookupDir(dir, gRotCos, gRotSin), 0.0).rgb;
    return float4(rgb * gIntensity, 1.0);
}
