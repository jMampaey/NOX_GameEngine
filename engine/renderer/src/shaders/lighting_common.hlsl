// -- Lighting math, shared by the renderer's shaders ------------------------
// Included by mesh_shader.hlsl (not a shader of its own). The CPU copy is
// lighting_math.hpp, tested in engine.tests: change both together.
//
// Units: light colour * intensity is the radiance a surface facing the light
// head-on receives (no 1/pi in the BRDF).

#ifndef NOX_LIGHTING_COMMON_HLSL
#define NOX_LIGHTING_COMMON_HLSL

// Blinn-Phong for every material until PBR replaces Brdf() with GGX
static const float kSpecularPower    = 32.0;
static const float kSpecularStrength = 0.25;

// Inverse square, smoothly windowed to exactly 0 at range (UE4):
// saturate(1 - (d/r)^4)^2 / (d^2 + 1)
float PointLightFalloff(float distance, float range) {
    if (range <= 0.0) return 0.0;
    const float ratio  = distance / range;
    const float r2     = ratio * ratio;
    const float window = saturate(1.0 - r2 * r2);
    return window * window / (distance * distance + 1.0);
}

// The one BRDF the light loop calls: Lambert + Blinn-Phong, times N.L.
// n, v, l unit length; l towards the light, v towards the camera.
float3 Brdf(float3 n, float3 v, float3 l, float3 albedo) {
    const float ndotl = saturate(dot(n, l));
    if (ndotl <= 0.0) return float3(0.0, 0.0, 0.0);
    const float3 hv   = v + l;
    const float3 h    = hv * rsqrt(max(dot(hv, hv), 1e-12)); // v == -l: no NaN
    const float  spec = kSpecularStrength * pow(saturate(dot(n, h)), kSpecularPower);
    return (albedo + spec) * ndotl;
}

// Ground colour facing straight down, sky straight up, linear in between
float3 HemisphereAmbient(float3 n, float3 sky, float3 ground) {
    return lerp(ground, sky, saturate(n.y * 0.5 + 0.5));
}

#endif
