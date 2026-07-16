// ── Bindings ───────────────────────────────────────────────────────────────
// b0 (slot 0): 48 root constants — world(16) + view(16) + proj(16), vertex-only
// b1 (slot 2):  1 root constant  — packed RGBA tint uint32, pixel-only
// t0 (slot 1): mesh texture SRV  — white 1x1 fallback when not bound
// s0          : linear wrap sampler (static)

cbuffer PerDraw : register(b0) {
    row_major float4x4 gWorld;
    row_major float4x4 gView;
    row_major float4x4 gProj;
};

cbuffer PerMaterial : register(b1) {
    uint gTintPacked; // RGBA8 packed — unpacked in PS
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
    float4 col   : COLOR;       // vertex colour * diffuse light
};

VSOut VSMain(VSIn v) {
    float4 world = mul(float4(v.pos, 1.0f), gWorld);
    float4 view  = mul(world, gView);
    float4 clip  = mul(view,  gProj);

    // Simple diffuse lighting with a fixed light direction
    float3 lightDir = normalize(float3(0.5f, 1.0f, -0.5f));
    // Derive the normal matrix from gWorld's column vectors (upper 3x3).
    // For a TRS matrix, normalizing each column strips the scale component,
    // leaving the rotation — which is equivalent to the inverse-transpose
    // of the upper 3x3 for non-uniform scale, with no extra cbuffer cost.
    float3 worldRight   = normalize(float3(gWorld[0][0], gWorld[1][0], gWorld[2][0]));
    float3 worldUp      = normalize(float3(gWorld[0][1], gWorld[1][1], gWorld[2][1]));
    float3 worldFwd     = normalize(float3(gWorld[0][2], gWorld[1][2], gWorld[2][2]));
    float3x3 normalMat  = float3x3(worldRight, worldUp, worldFwd);
    float3 n            = normalize(mul(v.normal, normalMat));
    float  ndotl    = saturate(dot(n, lightDir));
    float  light    = 0.2f + 0.8f * ndotl;

    VSOut o;
    o.pos = clip;
    o.uv  = v.uv;
    o.col = float4(v.colour.rgb * light, v.colour.a);
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    // Unpack RGBA8 tint — shift and normalise each channel
    float4 tint;
    tint.r = ((gTintPacked >> 0)  & 0xFF) / 255.0f;
    tint.g = ((gTintPacked >> 8)  & 0xFF) / 255.0f;
    tint.b = ((gTintPacked >> 16) & 0xFF) / 255.0f;
    tint.a = ((gTintPacked >> 24) & 0xFF) / 255.0f;

    float4 texSample = gTexture.Sample(gSampler, v.uv);
    return texSample * v.col * tint;
}
