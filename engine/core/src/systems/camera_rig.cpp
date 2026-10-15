#include "camera_rig.hpp"
#include "math.hpp"

#include <cmath>
#include <vector>

namespace CameraRig {

vec3 Forward(const float yawDegrees, const float pitchDegrees) {
    const float yaw   = yawDegrees * Math::TO_RAD;
    const float pitch = pitchDegrees * Math::TO_RAD;
    // (0, 0, -1) rotated by Rx(pitch), then Ry(yaw) — Math::TRS's order
    return {-cosf(pitch) * sinf(yaw), sinf(pitch), -cosf(pitch) * cosf(yaw)};
}

void ApplyLook(ThirdPersonCameraDesc& camera, const vec2& mouse, const vec2& stick, const float deltaTime) {
    // Mouse / stick right turns right: yaw decreases (positive yaw turns
    // towards -X). Mouse down looks down; stick up looks up.
    camera.yaw -= mouse.x * camera.mouseSensitivity + stick.x * camera.stickSpeed * deltaTime;

    // The stick has its own vertical speed: up / down usually wants to be slower
    float up = -mouse.y * camera.mouseSensitivity + stick.y * camera.stickPitchSpeed * deltaTime;
    if (camera.invertY) up = -up;
    camera.pitch = Math::Clamp(camera.pitch + up, camera.minPitch, camera.maxPitch);

    // Keep yaw in -180..180 so it never loses float precision over a long session
    camera.yaw = std::remainder(camera.yaw, 360.f);
}

float EaseDistance(const float current, const float allowed, const float returnSpeed, const float deltaTime) {
    if (allowed <= current) return allowed; // a wall came in between: in at once
    const float next = current + returnSpeed * deltaTime;
    return next < allowed ? next : allowed;
}

uint32_t Update(IScene* scene, IPhysics* physics, const IInput* input, const float deltaTime) {
    if (!scene) return 0;

    const ComponentTypeID type  = ComponentID<ThirdPersonCameraComponent>();
    const uint32_t        total = scene->GetEntitiesWith(type, nullptr, 0);
    if (total == 0) return 0;
    std::vector<EntityID> cameras(total);
    cameras.resize(scene->GetEntitiesWith(type, cameras.data(), total));

    vec2 mouse, stick;
    if (input) {
        mouse = input->Axis2D(InputAction(kLookAction));
        stick = input->Axis2D(InputAction(kLookStickAction));
    }

    uint32_t moved = 0;
    for (const EntityID camera : cameras) {
        ThirdPersonCameraComponent* rig = scene->Get<ThirdPersonCameraComponent>(camera);
        if (!rig) continue;
        if (scene->GetParent(camera) != INVALID_ENTITY) continue; // root only: writes the local transform

        const EntityID target = rig->target.IsValid() ? scene->FindEntityByUUID(rig->target) : INVALID_ENTITY;
        if (target == INVALID_ENTITY || target == camera) continue; // nothing to follow: stay put

        // 1. Orbit
        ApplyLook(*rig, mouse, stick, deltaTime);
        const vec3 forward = Forward(rig->yaw, rig->pitch);

        // 2. Follow: the target's world position (row 3 of its world matrix)
        mat4 world;
        scene->GetWorldTransform(target, &world);
        const vec3 pivot = vec3{world.m[3][0], world.m[3][1], world.m[3][2]} + rig->pivotOffset;
        if (!rig->active || rig->followLag <= 0.f) {
            rig->smoothedPivot = pivot;
        } else {
            const float t      = 1.f - expf(-deltaTime / rig->followLag);
            rig->smoothedPivot = Math::Lerp(rig->smoothedPivot, pivot, t);
        }

        // 3. Collide: sweep from the pivot back towards the camera
        float allowed = rig->distance;
        RayHit hit;
        if (physics && physics->SphereCast(rig->smoothedPivot, -forward, rig->distance, rig->collisionRadius,
                                           kCollisionMask, &hit))
            allowed = hit.distance;

        rig->currentDistance = rig->active ? EaseDistance(rig->currentDistance, allowed, rig->returnSpeed, deltaTime)
                                           : allowed;
        rig->active = true;

        // 4. Place the camera
        scene->SetLocalPosition(camera, rig->smoothedPivot - forward * rig->currentDistance);
        scene->SetLocalRotation(camera, {rig->pitch, rig->yaw, 0.f});
        ++moved;
    }
    return moved;
}

} // namespace CameraRig