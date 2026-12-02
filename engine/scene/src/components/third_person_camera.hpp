#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.ThirdPersonCamera (Phase 29, Step 5) ───────────────────────────────
// Follow camera settings, on the entity with the nox.Camera. Driven by
// CameraRig while playing; does nothing in Edit mode. The struct and its name
// live in types.hpp (ThirdPersonCameraDesc), so game.dll can read the yaw.
//
// Order 55: right after nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(ThirdPersonCameraComponent, 55, target, pivotOffset, distance, minPitch, maxPitch,
                            mouseSensitivity, stickSpeed, stickPitchSpeed, invertY, followLag, returnSpeed, collisionRadius, yaw,
                            pitch, currentDistance, smoothedPivot, active)
NOX_META(ThirdPersonCameraComponent) {
    r.Icon("camera");
    r.Meta(&ThirdPersonCameraComponent::target).Tooltip("The entity the camera follows");
    r.Meta(&ThirdPersonCameraComponent::pivotOffset).Range(-10.f, 10.f)
        .Tooltip("The point orbited, from the target's position (m)");
    r.Meta(&ThirdPersonCameraComponent::distance).Range(0.5f, 50.f).Tooltip("Distance from the pivot (m)");
    r.Meta(&ThirdPersonCameraComponent::minPitch).Range(-89.f, 89.f).Angle().Tooltip("Lowest pitch (looking down)");
    r.Meta(&ThirdPersonCameraComponent::maxPitch).Range(-89.f, 89.f).Angle().Tooltip("Highest pitch (looking up)");
    r.Meta(&ThirdPersonCameraComponent::mouseSensitivity).Range(0.f, 5.f).Tooltip("Degrees per mouse count");
    r.Meta(&ThirdPersonCameraComponent::stickSpeed).Range(0.f, 1000.f)
        .Tooltip("Turning left / right at full stick (degrees per second)");
    r.Meta(&ThirdPersonCameraComponent::stickPitchSpeed).Range(0.f, 1000.f)
        .Tooltip("Looking up / down at full stick (degrees per second)");
    r.Meta(&ThirdPersonCameraComponent::followLag).Range(0.f, 2.f)
        .Tooltip("Seconds to catch up with the target; 0 = locked to it");
    r.Meta(&ThirdPersonCameraComponent::returnSpeed).Range(0.1f, 100.f)
        .Tooltip("How fast it moves back out after a wall (m/s); moving in is instant");
    r.Meta(&ThirdPersonCameraComponent::collisionRadius).Range(0.f, 2.f)
        .Tooltip("Radius of the sphere that keeps the camera out of walls (m)");

    r.Meta(&ThirdPersonCameraComponent::yaw).Transient();
    r.Meta(&ThirdPersonCameraComponent::pitch).Transient();
    r.Meta(&ThirdPersonCameraComponent::currentDistance).Transient();
    r.Meta(&ThirdPersonCameraComponent::smoothedPivot).Transient();
    r.Meta(&ThirdPersonCameraComponent::active).Transient();

    r.Validate([](const ThirdPersonCameraComponent& c, ValidationError& error) {
        if (c.maxPitch <= c.minPitch) {
            error.Set("max pitch must be greater than min pitch");
            return false;
        }
        return true;
    });
}