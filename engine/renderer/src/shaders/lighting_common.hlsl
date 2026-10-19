// -- Lighting math, shared by the renderer's shaders ------------------------
// Included by mesh_shader.hlsl (not a shader of its own). The CPU copy is
// lighting_math.hpp, tested in engine.tests: change both together.
//
// Units: light colour * intensity is the radiance a surface facing the light
// head-on receives (no 1/pi on the diffuse term; specular is multiplied by
// pi to match).
//
// BRDF (PBR step 4): Cook-Torrance - GGX distribution, height-correlated
// Smith-GGX visibility, Schlick Fresnel - plus Lambert diffuse weighted by
// (1 - F) * (1 - metallic). Metallic-roughness (glTF):
//   F0 = lerp(0.04, albedo, metallic), alpha = roughness^2

#ifndef NOX_LIGHTING_COMMON_HLSL
#define NOX_LIGHTING_COMMON_HLSL

static const float kDielectricF0 = 0.04;
static const float kMinRoughness = 0.045; // below this the lobe is a delta a point light can't hit
static const float kPi           = 3.14159265358979;

struct BrdfSurface {
    float3 albedo;    // linear
    float  metallic;  // 0-1
    float  roughness; // 0-1, perceptual
};

// Inverse square, smoothly windowed to exactly 0 at range (UE4):
// saturate(1 - (d/r)^4)^2 / (d^2 + 1)
float PointLightFalloff(float distance, float range) {
    if (range <= 0.0) return 0.0;
    const float ratio  = distance / range;
    const float r2     = ratio * ratio;
    const float window = saturate(1.0 - r2 * r2);
    return window * window / (distance * distance + 1.0);
}

float DistributionGgx(float ndoth, float a) {
    const float a2 = a * a;
    const float d  = ndoth * ndoth * (a2 - 1.0) + 1.0;
    return a2 / (kPi * d * d);
}

// G / (4 N.L N.V), height-correlated
float VisibilitySmithGgx(float ndotl, float ndotv, float a) {
    const float a2 = a * a;
    const float gv = ndotl * sqrt(ndotv * ndotv * (1.0 - a2) + a2);
    const float gl = ndotv * sqrt(ndotl * ndotl * (1.0 - a2) + a2);
    return 0.5 / (gv + gl);
}

float3 FresnelSchlick(float3 f0, float vdoth) {
    const float m  = 1.0 - saturate(vdoth);
    const float m2 = m * m;
    return f0 + (1.0 - f0) * (m2 * m2 * m);
}

// The one BRDF the light loop calls: (diffuse + specular) * N.L.
// n, v, l unit length; l towards the light, v towards the camera.
float3 Brdf(float3 n, float3 v, float3 l, BrdfSurface s) {
    const float ndotl = dot(n, l);
    if (ndotl <= 0.0) return float3(0.0, 0.0, 0.0);

    const float  ndotv = max(dot(n, v), 1e-4);
    const float3 hv    = v + l;
    const float  hvLen = dot(hv, hv);
    const float3 h     = hvLen > 1e-12 ? hv * rsqrt(hvLen) : n; // v == -l: no half vector
    const float  ndoth = saturate(dot(n, h));
    const float  vdoth = saturate(dot(v, h));

    const float metallic  = saturate(s.metallic);
    const float roughness = max(saturate(s.roughness), kMinRoughness);
    const float a         = roughness * roughness;

    const float  dv       = hvLen > 1e-12 ? DistributionGgx(ndoth, a) * VisibilitySmithGgx(ndotl, ndotv, a) * kPi
                                          : 0.0; // ...so no specular (and no NaN)
    const float3 f0       = lerp(kDielectricF0.xxx, s.albedo, metallic);
    const float3 f        = FresnelSchlick(f0, vdoth);
    const float3 diffuse  = s.albedo * (1.0 - metallic) * (1.0 - f);
    return (diffuse + dv * f) * ndotl;
}

// Shading normal from a tangent-space normal-map sample (+Y, 0-1 RGB).
// sign: tangent w times the sign of the world matrix's determinant.
float3 PerturbNormal(float3 n, float3 t, float sign, float3 sampleRgb, float strength) {
    const float3 to = t - n * dot(t, n);
    const float  toLenSq = dot(to, to);
    if (toLenSq <= 1e-12) return n;
    const float3 T = to * rsqrt(toLenSq);
    const float3 B = cross(n, T) * (sign < 0.0 ? -1.0 : 1.0);

    const float2 xy = (sampleRgb.xy * 2.0 - 1.0) * strength;
    const float  z  = sampleRgb.z * 2.0 - 1.0;
    const float3 p  = T * xy.x + B * xy.y + n * z;
    const float  pLenSq = dot(p, p);
    return pLenSq > 1e-12 ? p * rsqrt(pLenSq) : n;
}

// Ground colour facing straight down, sky straight up, linear in between
float3 HemisphereAmbient(float3 n, float3 sky, float3 ground) {
    return lerp(ground, sky, saturate(n.y * 0.5 + 0.5));
}

#endif
