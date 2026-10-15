#pragma once

#include "lighting.hpp"
#include "types.hpp"

#include <cstdint>

// -- Light culling (Lighting, step 4) ---------------------------------------
// Picks the point lights one view can use: those whose sphere (position,
// range) touches the view frustum, and when that's more than the shader's
// budget, the ones nearest the camera. Pure CPU code with no D3D12, so
// engine.tests checks it without a GPU (test_light_culling.cpp).
//
// Plain forward shading: every pixel loops over this list, so the cap keeps
// the cost bounded. Clustered forward would replace this selection, not the
// shader's light loop.

namespace nox::render {

    /// Point lights per view the shader handles (Lighting design decision).
    inline constexpr uint32_t kMaxPointLightsPerView = 64;

    /// Writes into @p out the lights from @p lights that touch the frustum of
    /// @p viewProj (row-major, row vectors, D3D depth 0..1), at most
    /// @p maxLights of them: the nearest to @p cameraPosition first when there
    /// are more, ties kept in input order. Lights with no range or no
    /// intensity are skipped: they can't light anything.
    /// @return The number written (0 for null pointers or maxLights 0).
    uint32_t SelectPointLights(const PointLight* lights, uint32_t count, const mat4& viewProj,
                               const vec3& cameraPosition, uint32_t maxLights, PointLight* out);

    /// Whether a sphere touches the frustum of a row-major view-projection
    /// matrix (conservative: a sphere near a frustum corner may pass).
    bool SphereInFrustum(const mat4& viewProj, const vec3& center, float radius);

} // namespace nox::render