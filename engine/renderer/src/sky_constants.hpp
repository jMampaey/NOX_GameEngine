#pragma once

#include "lighting.hpp"
#include "math.hpp"
#include "view_mode.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

// ── Sky constants (HDR environment maps and sky, step 4) ───────────────────
// The C++ side of sky.hlsl's Sky cbuffer (b0), and the decisions around the
// sky pass, so they are tested in engine.tests without a GPU.
//
// The sky is one full-screen triangle at the far plane (depth 1), drawn after
// the opaque meshes with depth LESS_EQUAL and no depth write: it only covers
// pixels no mesh wrote. Each pixel turns its NDC position back into a world
// direction with the inverse of the camera's view-projection WITHOUT the
// camera position (the sky is infinitely far away: moving never changes it),
// turns that by the environment's rotation, and reads the cube's mip 0.
// SkyDirection below is the shader's maths on the CPU. Change both together.

namespace nox::render {

    struct alignas(16) SkyConstants {
        float invViewRotProj[4][4]; // row-major, row vector * matrix (as every matrix the CPU writes)
        float rotationCos;          // the environment's turn around +Y (EnvironmentLookupDir)
        float rotationSin;
        float intensity;            // nox.Environment skyIntensity, >= 0
        float pad;
    };

    static_assert(offsetof(SkyConstants, invViewRotProj) == 0);
    static_assert(offsetof(SkyConstants, rotationCos) == 64);
    static_assert(offsetof(SkyConstants, rotationSin) == 68);
    static_assert(offsetof(SkyConstants, intensity) == 72);
    static_assert(sizeof(SkyConstants) == 80);

    /// Whether a view draws the sky: the scene wants it, its environment is on
    /// the GPU, and the view mode shows lit colour (the debug modes keep the
    /// plain background, so their exact values aren't mixed with a picture).
    inline bool ShouldDrawSky(const SceneLighting& lighting, const bool environmentLoaded, const ViewMode mode) {
        return lighting.showSky && environmentLoaded && !ViewModeSkipsTonemap(mode);
    }

    /// The constants for a camera and the scene's environment settings.
    inline SkyConstants MakeSkyConstants(const mat4& view, const mat4& proj, const SceneLighting& lighting) {
        mat4 viewRot  = view;
        viewRot.m[3][0] = viewRot.m[3][1] = viewRot.m[3][2] = 0.f; // no translation: the sky stays put
        const mat4 inv = Math::Inverse(Math::MatMul(viewRot, proj));

        SkyConstants c = {};
        for (int r = 0; r < 4; ++r)
            for (int col = 0; col < 4; ++col) c.invViewRotProj[r][col] = inv.m[r][col];
        const float turn = std::isfinite(lighting.environmentRotation) ? lighting.environmentRotation : 0.f;
        c.rotationCos    = std::cos(turn);
        c.rotationSin    = std::sin(turn);
        c.intensity      = lighting.skyIntensity > 0.f ? lighting.skyIntensity : 0.f; // NaN too
        return c;
    }

    /// The world direction (unit length) the sky shows at an NDC position:
    /// sky.hlsl's PSMain before the rotation. +Y up on screen.
    inline vec3 SkyDirection(const SkyConstants& c, const float ndcX, const float ndcY) {
        const float in[4] = {ndcX, ndcY, 1.f, 1.f};
        float       p[4]  = {};
        for (int col = 0; col < 4; ++col)
            for (int k = 0; k < 4; ++k) p[col] += in[k] * c.invViewRotProj[k][col];
        const float w   = std::fabs(p[3]) > 1e-12f ? p[3] : 1.f;
        const vec3  d   = {p[0] / w, p[1] / w, p[2] / w};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        return len > 1e-12f ? vec3{d.x / len, d.y / len, d.z / len} : vec3{0.f, 0.f, 1.f};
    }

} // namespace nox::render