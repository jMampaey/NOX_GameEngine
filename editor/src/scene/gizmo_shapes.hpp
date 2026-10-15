#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

struct IScene;

namespace nox::editor {

    // ── Gizmo shapes (roadmap: Editor billboards & light gizmos, step 5) ────
    //
    // Wireframe shapes the Scene view draws for the selected entity, so you
    // can see what a light reaches and where a camera looks. This file is the
    // shared part: the shape description, the per-entity lookup and turning a
    // shape into lines. The shapes themselves are built in
    //   light_gizmos.cpp   directional arrow, point-light range sphere
    //   camera_gizmos.cpp   camera frustum
    //
    // Drawn straight into the Scene view as debug lines (IRenderer::
    // DrawDebugLines), not through IDebugDraw's queue: the Game view and
    // nox_game.exe never see them. Pure functions, unit-tested without a renderer.

    struct GizmoShape {
        enum class Kind : uint8_t { Arrow, Sphere, Frustum };

        Kind  kind = Kind::Arrow;
        vec3  origin;      // world position of the entity
        vec3  direction;   // Arrow: unit vector the light travels along
        float radius = 0;  // Sphere: the point light's range
        // Frustum: the camera's world basis (unit vectors) and lens
        vec3  forward, up, right;
        float fovYDegrees = 60.f;
        float aspect      = 16.f / 9.f; // width / height of the far rectangle
        float distance    = 0.f;        // how far the frustum is drawn
    };

    namespace Gizmos {

        // The shapes an entity's components call for, in this order: camera,
        // directional light, point light (an entity can have several).
        // Clears `out`; nothing for an entity without any of them.
        // `cameraAspect` is the width / height a camera's frustum is drawn at:
        // the Game view's, so the gizmo shows what the game sees. 0 (or any
        // unusable value) means "not known": kFrustumAspect.
        void ShapesFor(IScene* scene, EntityID entity, std::vector<GizmoShape>& out, float cameraAspect = 0.f);

        // Whether a shape belongs to a light (for "always show light ranges")
        [[nodiscard]] inline bool IsLight(const GizmoShape& shape) { return shape.kind != GizmoShape::Kind::Frustum; }

        // Appends the shape as a line list: pairs of points, one segment each
        void AppendLines(const GizmoShape& shape, std::vector<vec3>& out);

        // ── Shared helpers for the shape files ─────────────────────────────

        inline constexpr uint32_t kCircleSegments = 48;

        // A circle in the plane of two unit axes, as `segments` line segments
        void AppendCircle(const vec3& center, const vec3& axisA, const vec3& axisB, float radius, uint32_t segments,
                          std::vector<vec3>& out);

        // One segment: a and b appended as a pair
        inline void AppendLine(std::vector<vec3>& out, const vec3& a, const vec3& b) {
            out.push_back(a);
            out.push_back(b);
        }

    } // namespace Gizmos

} // namespace nox::editor