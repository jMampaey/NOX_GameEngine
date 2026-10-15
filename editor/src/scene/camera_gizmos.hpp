#pragma once

#include "gizmo_shapes.hpp"

#include <vector>

struct IScene;

namespace nox::editor::Gizmos {

    // ── Camera gizmo (roadmap: Editor billboards & light gizmos, step 5) ────
    // The view frustum of a nox.Camera at its field of view, cut off at a few
    // metres (or the far plane, if nearer), with a small triangle on top so
    // "up" is visible. Shared plumbing: gizmo_shapes.hpp.

    inline constexpr float kFrustumDistance = 3.f;         // metres, unless the far plane is nearer
    inline constexpr float kFrustumAspect   = 16.f / 9.f;  // when the Game view's size isn't known
    inline constexpr float kMinFrustumAspect = 0.1f;       // limits for a usable aspect; outside
    inline constexpr float kMaxFrustumAspect = 10.f;       // them kFrustumAspect is used

    // The aspect a frustum is drawn at: `aspect` if it is usable (finite,
    // kMinFrustumAspect..kMaxFrustumAspect), else kFrustumAspect
    [[nodiscard]] float FrustumAspect(float aspect);

    // Appends the entity's frustum if it has a camera, at `aspect` (width /
    // height, see FrustumAspect). `world` is its world matrix.
    void AppendCameraShape(IScene* scene, EntityID entity, const mat4& world, float aspect,
                           std::vector<GizmoShape>& out);

    // The lines of a frustum (see Gizmos::AppendLines)
    void AppendFrustumLines(const GizmoShape& frustum, std::vector<vec3>& out);

} // namespace nox::editor::Gizmos