#pragma once

#include "frustum.hpp"
#include "types.hpp"

#include <cstdint>

// -- Cascade maths (roadmap: Shadows, step 1) --------------------------------
// The CPU half of the directional light's cascaded shadow maps: where each
// cascade starts and ends, the light-space box that covers it, and which
// cascades a mesh may cast into. Pure CPU code with no D3D12, so engine.tests
// checks it without a GPU (test_cascade_math.cpp).
//
// Stable cascades (no shimmering when the camera moves or turns):
//   - each cascade covers a bounding SPHERE of its slice of the view frustum.
//     The sphere's radius depends only on the frustum's shape, never on where
//     the camera looks, so the shadow map's world size never changes;
//   - the sphere's centre is snapped to whole shadow-map texels in light
//     space, so a moving camera moves the map in whole texels and every
//     shadow edge lands on the same texels frame after frame.
//
// Conventions as everywhere in the engine: row-major matrices, row vectors
// (p' = p * M), D3D clip depth 0..1, view space left-handed with +Z forward.

namespace nox::render {

    /// At most this many cascades (the shadow map array's slices).
    inline constexpr uint32_t kMaxShadowCascades = 4;

    /// Share of a cascade's depth range, at its far end, over which it blends
    /// into the next cascade (hides the seam where the resolution changes).
    inline constexpr float kCascadeBlendBand = 0.1f;

    /// How far behind a cascade's box (towards the light) a caster may be and
    /// still be drawn into it, in world units. The shadow pass clamps such
    /// casters onto the box's near face (depth clip off), so they still shade
    /// what is inside the box.
    inline constexpr float kCasterReach = 500.f;

    /// What the cascades are built from: the project's shadow settings.
    /// Out-of-range values are clamped by BuildShadowCascades.
    struct CascadeSettings {
        uint32_t cascadeCount = 3;     ///< 1..kMaxShadowCascades.
        uint32_t resolution   = 2048;  ///< Shadow map size in texels per side (64..8192).
        float    maxDistance  = 60.f;  ///< Shadows end this far from the camera (view depth).
        float    splitLambda  = 0.7f;  ///< 0 = even splits, 1 = logarithmic; clamped to 0..1.
    };

    /// One cascade: a slice of the view frustum and the light-space box covering it.
    struct ShadowCascade {
        mat4    viewProj      = {};    ///< World -> the cascade's clip space (orthographic).
        Frustum casterVolume;          ///< The box, stretched kCasterReach towards the light.
        vec3    center        = {};    ///< Bounding sphere centre in world space, after snapping.
        float   radius        = 0.f;   ///< Bounding sphere radius (world units).
        float   splitNear     = 0.f;   ///< View depth where the cascade starts.
        float   splitFar      = 0.f;   ///< View depth where it ends.
        float   texelSize     = 0.f;   ///< World units per shadow-map texel.
    };

    /// Every cascade of one view, for one directional light.
    struct ShadowCascades {
        ShadowCascade cascades[kMaxShadowCascades];
        mat4          lightView = {};  ///< World -> light space (rotation only), shared by every cascade.
        uint32_t      count     = 0;   ///< 0 when there are no shadows (see valid).
        bool          valid     = false; ///< False: no usable camera or light direction.
    };

    /// Far depth of each cascade, by the practical split scheme: a blend of
    /// logarithmic and even splits. The last one is exactly @p maxDistance.
    /// @param nearPlane   The camera's near plane (> 0).
    /// @param maxDistance Where shadows end (> nearPlane).
    /// @param count       Number of cascades (1..kMaxShadowCascades).
    /// @param lambda      0 = even, 1 = logarithmic.
    /// @param[out] outFar Receives @p count far depths, increasing.
    void ComputeCascadeSplits(float nearPlane, float maxDistance, uint32_t count, float lambda, float* outFar);

    /// The rotation-only view matrix of a light travelling along @p direction:
    /// light-space +Z is the direction of travel. @p direction need not be
    /// unit length; zero or non-finite gives the identity.
    mat4 LightViewMatrix(const vec3& direction);

    /// Builds the cascades for one view.
    /// @param view      The camera's view matrix.
    /// @param proj      The camera's perspective projection (CameraMath::Perspective).
    ///                  Anything else (orthographic, degenerate) gives valid == false.
    /// @param direction The way the light travels (world space).
    /// @param settings  Cascade count, resolution, distance, split lambda.
    ShadowCascades BuildShadowCascades(const mat4& view, const mat4& proj, const vec3& direction,
                                       const CascadeSettings& settings);

    /// Which cascades a mesh may cast a shadow into: bit i set for cascade i.
    /// The mesh is the box @p localMin..@p localMax under @p world, as in
    /// Frustum::IntersectsBox. 0 when @p cascades isn't valid.
    uint32_t CascadeCasterMask(const ShadowCascades& cascades, const vec3& localMin, const vec3& localMax,
                               const mat4& world);

    /// The cascade a pixel at @p viewDepth reads, or -1 past the last one
    /// (no shadow there). Mirrors SelectCascade in the mesh shader.
    int SelectCascade(const ShadowCascades& cascades, float viewDepth);

    /// How much a pixel at @p viewDepth in cascade @p index blends into the
    /// next one: 0 before the cascade's last kCascadeBlendBand, rising to 1 at
    /// its far end. Always 0 for the last cascade (it fades to no shadow
    /// instead, see ShadowFadeOut). Mirrors the mesh shader.
    float CascadeBlendWeight(const ShadowCascades& cascades, int index, float viewDepth);

    /// How much shadow is left at @p viewDepth: 1 before the last cascade's
    /// blend band, falling to 0 at maxDistance, so shadows don't end in a hard
    /// line. Mirrors the mesh shader.
    float ShadowFadeOut(const ShadowCascades& cascades, float viewDepth);

} // namespace nox::render