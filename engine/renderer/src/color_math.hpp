#pragma once

#include <cmath>

// ── Colour math ────────────────────────────────────────────────────────────
// The CPU copy of shaders/color_common.hlsl: sRGB <-> linear, ACES tonemap
// and exposure. The renderer's shaders use the HLSL versions; this file
// exists so engine.tests can pin the curves down (test_color_math.cpp).
// Change both files together.

namespace nox::render {

    /// Exact sRGB transfer function (IEC 61966-2-1), per channel, 0-1.
    inline float SrgbToLinear(const float c) {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }

    inline float LinearToSrgb(const float c) {
        return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    }

    /// Krzysztof Narkowicz's fitted ACES filmic curve. Input: linear scene
    /// colour times exposure. Output: linear display colour, 0-1. Negative
    /// input is clamped to 0 first: the rational fit maps large negative
    /// values to white.
    inline float AcesFitted(float x) {
        if (!(x > 0.f)) x = 0.f; // NaN too
        const float v = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
        return v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
    }

    /// Exposure in EV (stops) as a multiplier: 0 EV = 1, +1 EV = 2.
    inline float ExposureScale(const float ev) { return std::exp2(ev); }

    /// The whole tonemap pass for one channel: exposure, ACES, sRGB encode.
    inline float TonemapToDisplay(const float linear, const float ev) {
        return LinearToSrgb(AcesFitted(linear * ExposureScale(ev)));
    }

} // namespace nox::render