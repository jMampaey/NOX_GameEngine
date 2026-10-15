#pragma once

#include "types.hpp"

/// @file
/// Camera-facing screen-space icons for IRenderer::DrawBillboards.

/// One camera-facing icon at a point in the world.
///
/// Drawn as a square of #sizePixels at any distance, centred on the point's
/// position on screen, with the part of the texture given by #uvRect. Every
/// pixel of it has the point's depth, so a billboard is hidden or shown as a
/// whole by what lies between the camera and the point (like debug text).
struct Billboard {
    vec3  position;                      ///< World-space centre.
    float sizePixels = 32.f;             ///< Edge length in pixels, rounded to whole pixels (1-512).
    vec4  uvRect     = {0.f, 0.f, 1.f, 1.f}; ///< u0, v0, u1, v1 in the texture.
    vec4  tint       = {1.f, 1.f, 1.f, 1.f}; ///< Multiplies the texture sample (RGBA, display colour).
};

/// Largest billboard edge in pixels; bigger sizes are clamped to it.
inline constexpr float kMaxBillboardPixels = 512.f;