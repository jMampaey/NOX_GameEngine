#pragma once

#include "gizmo_shapes.hpp"

#include <vector>

struct IScene;

namespace nox::editor::Gizmos {

    // ── Light gizmos (roadmap: Editor billboards & light gizmos, step 5) ────
    //   - directional light: an arrow along the direction the light travels
    //   - point light:       its range, as three circles (a wire sphere)
    // With "always show light ranges" every light's shape is drawn, dimmer
    // when not selected (SceneViewPanel). Shared plumbing: gizmo_shapes.hpp.

    inline constexpr float kArrowLength = 2.f; // metres

    // Appends the entity's directional-light arrow, then its point-light
    // sphere, if it has those components. `world` is its world matrix.
    void AppendLightShapes(IScene* scene, EntityID entity, const mat4& world, std::vector<GizmoShape>& out);

    // The lines of one shape (see Gizmos::AppendLines)
    void AppendArrowLines(const GizmoShape& arrow, std::vector<vec3>& out);
    void AppendSphereLines(const GizmoShape& sphere, std::vector<vec3>& out);

} // namespace nox::editor::Gizmos