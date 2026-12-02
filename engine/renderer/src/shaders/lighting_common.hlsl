// -- Lighting math, shared by the renderer's shaders ------------------------
// Included by mesh_shader.hlsl (not a shader of its own). The CPU copies are
// lighting_math.hpp and ibl_math.hpp, tested in engine.tests: change both
// together.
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

// -- Ambient light (PBR step 5) ----------------------------------------------
// Without an environment map the hemisphere is the whole environment:
// ambient specular is the hemisphere seen along the reflection, times the
// environment BRDF.

// Split-sum environment BRDF, Karis' analytic fit (mobile, 2014)
float3 EnvBrdfApprox(float3 f0, float roughness, float ndotv) {
    const float4 c0   = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1   = float4(1.0, 0.0425, 1.04, -0.04);
    const float4 r    = roughness * c0 + c1;
    const float  a004 = min(r.x * r.x, exp2(-9.28 * ndotv)) * r.x + r.y;
    const float2 ab   = float2(-1.04, 1.04) * a004 + r.zw;
    return saturate(f0 * ab.x + ab.y); // the fit dips just below 0 for F0 near 0
}

// Rough reflections come from nearer the normal (Frostbite)
float3 SpecularDominantDir(float3 n, float3 r, float roughness) {
    const float  a      = roughness * roughness;
    const float  smooth = (1.0 - a) * (sqrt(1.0 - a) + a);
    const float3 d      = lerp(n, r, smooth);
    const float  dLenSq = dot(d, d);
    return dLenSq > 1e-12 ? d * rsqrt(dLenSq) : n;
}

// Ambient occlusion as it applies to specular (Lagarde)
float SpecularOcclusion(float ndotv, float ao, float roughness) {
    const float a = roughness * roughness;
    return saturate(pow(ndotv + ao, exp2(-16.0 * a - 1.0)) - 1.0 + ao);
}

// Diffuse (no diffuse for metals) + specular ambient, each occluded
float3 AmbientLighting(float3 n, float3 v, BrdfSurface s, float ao, float3 sky, float3 ground) {
    const float metallic  = saturate(s.metallic);
    const float roughness = max(saturate(s.roughness), kMinRoughness);
    const float ndotv     = max(dot(n, v), 1e-4);
    const float occlusion = saturate(ao);

    const float3 f0   = lerp(kDielectricF0.xxx, s.albedo, metallic);
    const float3 env  = EnvBrdfApprox(f0, roughness, ndotv);
    const float3 r    = reflect(-v, n);
    const float3 spec = HemisphereAmbient(SpecularDominantDir(n, r, roughness), sky, ground);
    const float3 diff = HemisphereAmbient(n, sky, ground);

    const float so = SpecularOcclusion(ndotv, occlusion, roughness);
    const float kd = (1.0 - metallic) * occlusion;
    return diff * s.albedo * kd * (1.0 - env) + spec * env * so;
}

// -- Image-based lighting (HDR environment maps, step 3) ---------------------
// The same split sum with an environment map (ibl_math.hpp is the CPU copy):
// diffuse from the SH9 irradiance, specular from the prefiltered cube at the
// roughness' mip, weighted by the BRDF LUT with multi-scatter compensation.

// SH9 at a unit direction; coefficient i's RGB in sh[i].rgb (NoxEnvShBasis order)
float3 EvalSh9(float4 sh[9], float3 d) {
    float3 r = sh[0].rgb * 0.282095;
    r += sh[1].rgb * (0.488603 * d.y);
    r += sh[2].rgb * (0.488603 * d.z);
    r += sh[3].rgb * (0.488603 * d.x);
    r += sh[4].rgb * (1.092548 * d.x * d.y);
    r += sh[5].rgb * (1.092548 * d.y * d.z);
    r += sh[6].rgb * (0.315392 * (3.0 * d.z * d.z - 1.0));
    r += sh[7].rgb * (1.092548 * d.x * d.z);
    r += sh[8].rgb * (0.546274 * (d.x * d.x - d.y * d.y));
    return r;
}

// A world direction in the map's own frame: the map is turned around +Y by
// the angle (cos c, sin s), so the lookup turns back (EnvironmentLookupDir)
float3 EnvironmentLookupDir(float3 d, float c, float s) {
    return float3(d.x * c - d.z * s, d.y, d.x * s + d.z * c);
}

// F0 * A + B, scaled by 1 + F0 (1 / Ess - 1), Ess = A + B (EnvBrdfFromLut)
float3 EnvBrdfFromLut(float3 f0, float2 ab) {
    const float ess = ab.x + ab.y;
    const float3 single = f0 * ab.x + ab.y;
    return ess > 1e-4 ? single * (1.0 + f0 * (1.0 / ess - 1.0)) : single;
}

// The IBL counterpart of AmbientLighting (AmbientLightingIbl)
float3 AmbientLightingIbl(float3 n, float3 v, BrdfSurface s, float ao, float4 sh[9], float rotCos, float rotSin,
                          TextureCube cube, Texture2D<float2> lut, SamplerState linearClamp, float maxLod, float intensity) {
    const float metallic  = saturate(s.metallic);
    const float roughness = max(saturate(s.roughness), kMinRoughness);
    const float ndotv     = max(dot(n, v), 1e-4);
    const float occlusion = saturate(ao);

    const float3 f0   = lerp(kDielectricF0.xxx, s.albedo, metallic);
    const float2 ab   = lut.SampleLevel(linearClamp, float2(ndotv, roughness), 0.0).rg;
    const float3 brdf = EnvBrdfFromLut(f0, ab);

    const float3 diff = max(EvalSh9(sh, EnvironmentLookupDir(n, rotCos, rotSin)), 0.0);

    const float3 r    = reflect(-v, n);
    const float3 dir  = EnvironmentLookupDir(SpecularDominantDir(n, r, roughness), rotCos, rotSin);
    const float3 spec = cube.SampleLevel(linearClamp, dir, roughness * maxLod).rgb;

    const float so = SpecularOcclusion(ndotv, occlusion, roughness);
    const float kd = (1.0 - metallic) * occlusion;
    return (diff * s.albedo * kd * (1.0 - brdf) + spec * brdf * so) * intensity;
}

#endif
