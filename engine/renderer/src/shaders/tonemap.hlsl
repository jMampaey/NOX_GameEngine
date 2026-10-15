// -- Tonemap pass -----------------------------------------------------------
// Full-screen triangle that turns a view's HDR scene colour into the view's
// display target: exposure, ACES, sRGB encode. Runs once per view, before
// the overlays (outline, debug lines, debug text), which are drawn straight
// into the display target with their exact colours.
//
// b0 (slot 0): 4 root constants - exposure scale (2^EV), raw flag + pad
//
// Raw (debug view modes Unlit and Normals): the scene colour is already the
// exact colour to show, so only the sRGB encode runs (clamped to 0-1).
// t0 (slot 1): the view's HDR target (R16G16B16A16_FLOAT)

#include "color_common.hlsl"

cbuffer Tonemap : register(b0) {
    float  gExposureScale;
    float  gRawColor;      // 1: skip exposure and ACES
    float2 gTonemapPad;
};

Texture2D<float4> gHdr : register(t0);

float4 VSTonemap(uint id : SV_VertexID) : SV_POSITION {
    // Full-screen triangle: (-1,1), (3,1), (-1,-3)
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float4 PSTonemap(float4 pos : SV_POSITION) : SV_TARGET {
    // Same size as the display target: Load the exact pixel, no filtering
    const float3 hdr = gHdr.Load(int3(int2(pos.xy), 0)).rgb;
    if (gRawColor > 0.5) return float4(LinearToSrgb(saturate(hdr)), 1.0);
    return float4(LinearToSrgb(AcesFitted(hdr * gExposureScale)), 1.0);
}
