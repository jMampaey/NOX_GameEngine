#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.CharacterController (Phase 29, Step 3) ─────────────────────────────
// A kinematic character capsule, moved by CharacterSync (PhysicsSync) in the
// fixed physics step. The struct and its name live in types.hpp
// (CharacterControllerDesc), so game.dll can Get<> it; this header adds the
// field list, metadata and the native-table entry.
//
// Authored fields are edited in the Inspector and saved. The runtime fields
// (moveVelocity, jumpSpeed, velocity, grounded) are Transient: hidden, never
// in .noxscene, so every Play starts from rest.
//
// Order 45: after nox.RigidBody (40), before nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(CharacterControllerComponent, 45, radius, height, maxSlope, stepHeight, snapDistance,
                            gravityScale, moveVelocity, jumpSpeed, velocity, grounded)
NOX_META(CharacterControllerComponent) {
    r.Icon("person-standing");
    r.Meta(&CharacterControllerComponent::radius).Range(0.05f, 5.f).Tooltip("Capsule radius (m)");
    r.Meta(&CharacterControllerComponent::height).Range(0.1f, 10.f).Tooltip("Feet to top (m)");
    r.Meta(&CharacterControllerComponent::maxSlope).Range(0.f, 89.f).Angle()
        .Tooltip("Steepest ground it can walk up; steeper ground slides it off");
    r.Meta(&CharacterControllerComponent::stepHeight).Range(0.f, 2.f)
        .Tooltip("Highest step walked up without jumping (m)");
    r.Meta(&CharacterControllerComponent::snapDistance).Range(0.f, 2.f)
        .Tooltip("How far it sticks to the floor walking down slopes and steps (m)");
    r.Meta(&CharacterControllerComponent::gravityScale).Range(-10.f, 10.f)
        .Tooltip("Multiplier on the project's gravity");

    r.Meta(&CharacterControllerComponent::moveVelocity).Transient();
    r.Meta(&CharacterControllerComponent::jumpSpeed).Transient();
    r.Meta(&CharacterControllerComponent::velocity).Transient();
    r.Meta(&CharacterControllerComponent::grounded).Transient();

    r.Validate([](const CharacterControllerComponent& c, ValidationError& error) {
        if (c.height < 2.f * c.radius) {
            error.Set("height must be at least twice the radius");
            return false;
        }
        return true;
    });
}