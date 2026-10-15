#include "camera_gizmos.hpp"
#include "i_scene.hpp"
#include "math.hpp"

#include <cmath>

namespace nox::editor::Gizmos {

    float FrustumAspect(const float aspect) {
        return std::isfinite(aspect) && aspect >= kMinFrustumAspect && aspect <= kMaxFrustumAspect ? aspect
                                                                                                    : kFrustumAspect;
    }

    void AppendCameraShape(IScene* scene, const EntityID entity, const mat4& world, const float aspect,
                           std::vector<GizmoShape>& out) {
        CameraDesc camera;
        if (!scene || !scene->GetCamera(entity, &camera)) return;

        // Looks down local -Z, +Y up: camera_math.hpp's convention, basis built
        // like CameraMath::ViewFromWorld
        const vec3 axisY = Math::Normalize(vec3{world.m[1][0], world.m[1][1], world.m[1][2]});
        const vec3 axisZ = Math::Normalize(vec3{world.m[2][0], world.m[2][1], world.m[2][2]});

        GizmoShape shape;
        shape.kind        = GizmoShape::Kind::Frustum;
        shape.origin      = {world.m[3][0], world.m[3][1], world.m[3][2]};
        shape.forward     = vec3{-axisZ.x, -axisZ.y, -axisZ.z};
        shape.right       = Math::Normalize(Math::Cross(shape.forward, axisY));
        shape.up          = Math::Cross(shape.right, shape.forward);
        shape.fovYDegrees = camera.fovYDegrees;
        shape.aspect      = FrustumAspect(aspect);
        shape.distance    = camera.farPlane > 0.f && camera.farPlane < kFrustumDistance ? camera.farPlane
                                                                                        : kFrustumDistance;
        if (Math::LengthSquared(shape.forward) > 0.5f) out.push_back(shape); // not with a zero scale
    }

    void AppendFrustumLines(const GizmoShape& frustum, std::vector<vec3>& out) {
        constexpr float kDegToRad = 3.14159265358979f / 180.f;
        const float     d         = frustum.distance;
        const float     halfH     = d * std::tan(frustum.fovYDegrees * 0.5f * kDegToRad);
        const float     halfW     = halfH * FrustumAspect(frustum.aspect);
        const vec3      c         = frustum.origin + frustum.forward * d;
        const vec3      tl        = c + frustum.up * halfH - frustum.right * halfW;
        const vec3      tr        = c + frustum.up * halfH + frustum.right * halfW;
        const vec3      br        = c - frustum.up * halfH + frustum.right * halfW;
        const vec3      bl        = c - frustum.up * halfH - frustum.right * halfW;

        AppendLine(out, frustum.origin, tl); // four edges from the lens
        AppendLine(out, frustum.origin, tr);
        AppendLine(out, frustum.origin, br);
        AppendLine(out, frustum.origin, bl);
        AppendLine(out, tl, tr); // the far rectangle
        AppendLine(out, tr, br);
        AppendLine(out, br, bl);
        AppendLine(out, bl, tl);

        // A small triangle on top, so "up" is visible
        const vec3 top = c + frustum.up * (halfH * 1.3f);
        AppendLine(out, tl + (tr - tl) * 0.35f, top);
        AppendLine(out, top, tl + (tr - tl) * 0.65f);
    }

} // namespace nox::editor::Gizmos