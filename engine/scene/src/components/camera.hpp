#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.Camera ─────────────────────────────────────────────────────────────
// Lens settings; the view comes from the entity's world transform. The Game
// view looks through the primary camera (lowest entity ID if several). The
// EnTT component IS the CameraDesc, like the rigidbody.

using CameraComponent = CameraDesc;

NOX_ENGINE_COMPONENT(CameraComponent, "nox.Camera", 50, fovYDegrees, nearPlane, farPlane, primary)
NOX_META(CameraComponent) {
    r.Icon("video");
    r.Meta(&CameraComponent::fovYDegrees).Range(1.f, 179.f).Angle().Tooltip("Vertical field of view");
    r.Meta(&CameraComponent::nearPlane).Range(0.001f, 1000000.f);
    r.Meta(&CameraComponent::farPlane).Range(0.01f, 10000000.f);
    r.Meta(&CameraComponent::primary).Tooltip("The Game view looks through the primary camera");
    r.Validate([](const CameraComponent& camera, ValidationError& error) {
        if (camera.farPlane <= camera.nearPlane) {
            error.Set("far must be greater than near");
            return false;
        }
        return true;
    });
}