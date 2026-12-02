// -- Colour math, shared by the renderer's shaders --------------------------
// Included by mesh_shader.hlsl and tonemap.hlsl (not a shader of its own).
// The CPU copy is color_math.hpp, tested in engine.tests: change both together.

#ifndef NOX_COLOR_COMMON_HLSL
#define NOX_COLOR_COMMON_HLSL

// Exact sRGB transfer function (IEC 61966-2-1)
float3 SrgbToLinear(float3 c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

float3 LinearToSrgb(float3 c) {
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

// Krzysztof Narkowicz's fitted ACES filmic curve: linear scene colour (times
// exposure) in, linear display colour (0-1) out. Negative input is clamped
// first: the rational fit maps large negative values to white
float3 AcesFitted(float3 x) {
    x = max(x, 0.0);
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

#endif
