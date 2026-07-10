cbuffer PerDraw : register(b0) {
    row_major float4x4 gWorld;
    row_major float4x4 gView;
    row_major float4x4 gProj;
};

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float4 colour : COLOR;      // R8G8B8A8_UNORM unpacked to float4 by D3D
};

struct VSOut {
    float4 pos : SV_POSITION;
    float4 col : COLOR;
};

VSOut VSMain(VSIn v) {
    float4 world = mul(float4(v.pos, 1.0f), gWorld);
    float4 view  = mul(world,  gView);
    float4 clip  = mul(view,   gProj);

    // Simple diffuse lighting with a fixed light direction
    float3 lightDir = normalize(float3(0.5f, 1.0f, -0.5f));
    float3 n        = normalize(mul(float4(v.normal, 0.0f), gWorld).xyz);
    float  ndotl    = saturate(dot(n, lightDir));
    float  light    = 0.2f + 0.8f * ndotl;

    VSOut o;
    o.pos = clip;
    o.col = float4(v.colour.rgb * light, v.colour.a);
    return o;
}

float4 PSMain(VSOut v) : SV_TARGET {
    return v.col;
}

