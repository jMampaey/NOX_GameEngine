#pragma once

#include "lighting.hpp"
#include "nox_env.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

// ── Environment constants (HDR environment maps and sky, step 3b) ──────────
// The C++ side of mesh_shader.hlsl's Environment cbuffer (b3): what the
// shading pass needs to light a view with an environment map. Written once
// per view (D3D12Renderer::BindEnvironment) next to the shadow constants.
// Every field sits where HLSL's packing puts it; the static_asserts below and
// engine.tests (test_environment_constants.cpp) guard that. Change both
// files together.
//
// The cube (t8) and the BRDF LUT (t9) are descriptor tables; without an
// environment hasEnvironment is 0, t8 is a null SRV and the shader takes the
// hemisphere path, exactly as before.

namespace nox::render {

    struct alignas(16) EnvironmentConstants {
        // SH9 irradiance: coefficient i's RGB in sh[i][0..2] (float4 per
        // coefficient: HLSL arrays put every element in its own register)
        float    sh[9][4];
        uint32_t hasEnvironment; // 0: hemisphere ambient (FrameConstants), 1: the map
        float    maxLod;         // the cube's last mip: roughness 1 is read there
        float    intensity;      // nox.Environment iblIntensity, >= 0
        float    pad0;
        float    rotationCos;    // cos / sin of the map's turn around +Y
        float    rotationSin;
        float    pad1[2];
    };

    static_assert(offsetof(EnvironmentConstants, sh) == 0);
    static_assert(offsetof(EnvironmentConstants, hasEnvironment) == 144);
    static_assert(offsetof(EnvironmentConstants, maxLod) == 148);
    static_assert(offsetof(EnvironmentConstants, intensity) == 152);
    static_assert(offsetof(EnvironmentConstants, rotationCos) == 160);
    static_assert(offsetof(EnvironmentConstants, rotationSin) == 164);
    static_assert(sizeof(EnvironmentConstants) == 176);
    static_assert(sizeof(EnvironmentConstants) <= 256, "one 256-byte CBV slot");

    /// What the renderer keeps of an uploaded environment for the constants.
    struct EnvironmentInfo {
        float    irradianceSh[NOX_ENV_SH_FLOATS] = {};
        uint32_t mipCount = 0;
    };

    /// "No environment": the shader uses the hemisphere.
    inline EnvironmentConstants NoEnvironmentConstants() {
        EnvironmentConstants c = {};
        c.rotationCos          = 1.f;
        return c;
    }

    /// The constants for a view lit by @p info with @p lighting's settings.
    /// A null @p info (none, not loaded, destroyed) gives NoEnvironmentConstants().
    inline EnvironmentConstants MakeEnvironmentConstants(const SceneLighting& lighting, const EnvironmentInfo* info) {
        if (!info || info->mipCount == 0) return NoEnvironmentConstants();

        EnvironmentConstants c = {};
        for (uint32_t i = 0; i < 9; ++i)
            for (uint32_t ch = 0; ch < 3; ++ch) c.sh[i][ch] = info->irradianceSh[i * 3 + ch];
        c.hasEnvironment = 1;
        c.maxLod         = static_cast<float>(info->mipCount - 1);
        c.intensity      = lighting.iblIntensity > 0.f ? lighting.iblIntensity : 0.f; // NaN too
        const float turn = std::isfinite(lighting.environmentRotation) ? lighting.environmentRotation : 0.f;
        c.rotationCos    = std::cos(turn);
        c.rotationSin    = std::sin(turn);
        return c;
    }

} // namespace nox::render