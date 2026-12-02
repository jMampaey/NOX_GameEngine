#include "gizmo_shapes.hpp"
#include "camera_gizmos.hpp"
#include "light_gizmos.hpp"
#include "i_scene.hpp"

#include <cmath>

namespace nox::editor::Gizmos {

    void ShapesFor(IScene* scene, const EntityID entity, std::vector<GizmoShape>& out, const float cameraAspect) {
        out.clear();
        if (!scene || entity == INVALID_ENTITY) return;

        mat4 world;
        scene->GetWorldTransform(entity, &world);

        AppendCameraShape(scene, entity, world, cameraAspect, out);
        AppendLightShapes(scene, entity, world, out);
    }

    void AppendLines(const GizmoShape& shape, std::vector<vec3>& out) {
        switch (shape.kind) {
            case GizmoShape::Kind::Arrow:   AppendArrowLines(shape, out); break;
            case GizmoShape::Kind::Sphere:  AppendSphereLines(shape, out); break;
            case GizmoShape::Kind::Frustum: AppendFrustumLines(shape, out); break;
        }
    }

    void AppendCircle(const vec3& center, const vec3& axisA, const vec3& axisB, const float radius,
                      const uint32_t segments, std::vector<vec3>& out) {
        if (segments < 3 || !(radius > 0.f)) return;
        constexpr float kTwoPi = 6.28318530718f;
        const float     step   = kTwoPi / static_cast<float>(segments);
        vec3            prev   = center + axisA * radius;
        for (uint32_t i = 1; i <= segments; ++i) {
            const float a    = step * static_cast<float>(i);
            const vec3  next = center + axisA * (std::cos(a) * radius) + axisB * (std::sin(a) * radius);
            AppendLine(out, prev, next);
            prev = next;
        }
    }

} // namespace nox::editor::Gizmos