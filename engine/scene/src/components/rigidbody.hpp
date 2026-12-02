#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.RigidBody ──────────────────────────────────────────────────────────
// Authored body settings; the body itself is created when Play starts (only
// for root entities). The EnTT component IS the RigidBodyDesc (Phase 17, Step
// 5b): reflection lists fields by member pointer, which can't reach into a
// nested member. Each size field is only part of the data for the shapes that
// use it, and mass only for moving bodies — VisibleIf hides the rest in the
// Inspector and leaves them out of saved files (they keep their values).
//
// layer (Phase 29): Auto picks World for static bodies and Dynamic for the
// rest, so scenes saved before the field existed load with the same layers.

using RigidBodyComponent = RigidBodyDesc;

NOX_REFLECT_ENUM(ShapeType, "Box", "Sphere", "Capsule")
NOX_REFLECT_ENUM(MotionType, "Static", "Dynamic", "Kinematic")
NOX_REFLECT_ENUM(CollisionLayer, "World", "Dynamic", "Character", "Enemy", "Trigger", "Auto")

NOX_ENGINE_COMPONENT(RigidBodyComponent, "nox.RigidBody", 40, shape, motion, halfExtents, radius, halfHeight, offset,
                     mass, layer)
NOX_META(RigidBodyComponent) {
    r.Icon("weight");
    r.Meta(&RigidBodyComponent::halfExtents).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Box;
    });
    r.Meta(&RigidBodyComponent::radius).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Sphere || b.shape == ShapeType::Capsule;
    });
    r.Meta(&RigidBodyComponent::halfHeight).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Capsule;
    });
    r.Meta(&RigidBodyComponent::offset).Tooltip(
        "Collider centre relative to the entity, in metres, turning with it (scale doesn't apply)");
    r.Meta(&RigidBodyComponent::mass).Range(0.001f, 100000.f).Tooltip("Kilograms").VisibleIf(
        [](const RigidBodyDesc& b) { return b.motion != MotionType::Static; });
    r.Meta(&RigidBodyComponent::layer).Tooltip(
        "Collision layer. Auto: World for static bodies, Dynamic for moving ones");
}