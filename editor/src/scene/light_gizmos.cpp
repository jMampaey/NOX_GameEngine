#include "light_gizmos.hpp"
#include "i_scene.hpp"
#include "lighting.hpp"
#include "math.hpp"

#include <cmath>

namespace nox::editor::Gizmos {

    namespace {
        // Any unit vector perpendicular to v (v unit length)
        vec3 Perpendicular(const vec3& v) {
            const vec3 helper = std::fabs(v.y) < 0.9f ? vec3{0.f, 1.f, 0.f} : vec3{1.f, 0.f, 0.f};
            return Math::Normalize(Math::Cross(v, helper));
        }
    }

    void AppendLightShapes(IScene* scene, const EntityID entity, const mat4& world, std::vector<GizmoShape>& out) {
        if (!scene) return;
        const vec3 origin = {world.m[3][0], world.m[3][1], world.m[3][2]};

        // Directional light: along local -Z, like RenderSystem::CollectLighting
        if (scene->Get<DirectionalLightComponent>(entity)) {
            const vec3 axisZ = Math::Normalize(vec3{world.m[2][0], world.m[2][1], world.m[2][2]});
            GizmoShape shape;
            shape.kind      = GizmoShape::Kind::Arrow;
            shape.origin    = origin;
            shape.direction = Math::LengthSquared(axisZ) > 0.5f ? vec3{-axisZ.x, -axisZ.y, -axisZ.z}
                                                                 : vec3{0.f, -1.f, 0.f}; // zero scale: straight down
            out.push_back(shape);
        }

        // Point light: its range around its position
        if (const PointLightComponent* point = scene->Get<PointLightComponent>(entity)) {
            GizmoShape shape;
            shape.kind   = GizmoShape::Kind::Sphere;
            shape.origin = origin;
            shape.radius = point->range > 0.f ? point->range : 0.f;
            out.push_back(shape);
        }
    }

    void AppendArrowLines(const GizmoShape& arrow, std::vector<vec3>& out) {
        const vec3  dir  = Math::Normalize(arrow.direction);
        const vec3  tip  = arrow.origin + dir * kArrowLength;
        const vec3  back = tip - dir * (kArrowLength * 0.2f);
        const vec3  p    = Perpendicular(dir);
        const vec3  q    = Math::Cross(dir, p);
        const float w    = kArrowLength * 0.08f;
        AppendLine(out, arrow.origin, tip); // the shaft
        AppendLine(out, tip, back + p * w); // four head lines
        AppendLine(out, tip, back - p * w);
        AppendLine(out, tip, back + q * w);
        AppendLine(out, tip, back - q * w);
    }

    void AppendSphereLines(const GizmoShape& sphere, std::vector<vec3>& out) {
        const vec3 x = {1.f, 0.f, 0.f}, y = {0.f, 1.f, 0.f}, z = {0.f, 0.f, 1.f};
        AppendCircle(sphere.origin, x, y, sphere.radius, kCircleSegments, out);
        AppendCircle(sphere.origin, x, z, sphere.radius, kCircleSegments, out);
        AppendCircle(sphere.origin, y, z, sphere.radius, kCircleSegments, out);
    }

} // namespace nox::editor::Gizmos