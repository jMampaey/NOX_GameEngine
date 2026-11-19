#pragma once

#include "../native_component.hpp"
#include "rigidbody.hpp" // ShapeType's reflection lives there
#include "types.hpp"

// ── nox.Trigger (Physics triggers and a first attack, D2) ──────────────────
// A volume that reports what enters and leaves it (EVENT_TRIGGER_ENTER /
// EXIT) and pushes nothing. The struct and its name live in types.hpp
// (TriggerDesc), so game.dll can Get<> it; this header adds the field list,
// metadata and the native-table entry. PhysicsSync makes it a static sensor
// on the Trigger layer when Play starts (root entities only).
//
// Each size field only matters for the shapes that use it: VisibleIf hides
// the rest in the Inspector and leaves them out of saved files.
//
// Order 42: after nox.RigidBody (40), before nox.CharacterController (45).

NOX_ENGINE_COMPONENT_FIELDS(TriggerComponent, 42, shape, halfExtents, radius, halfHeight, offset, reportDynamic,
                            reportCharacters, reportEnemies)
NOX_META(TriggerComponent) {
    r.Icon("scan");
    r.Meta(&TriggerComponent::shape).Tooltip("Volume shape");
    r.Meta(&TriggerComponent::halfExtents).Range(0.001f, 1000.f).VisibleIf([](const TriggerDesc& t) {
        return t.shape == ShapeType::Box;
    });
    r.Meta(&TriggerComponent::radius).Range(0.001f, 1000.f).VisibleIf([](const TriggerDesc& t) {
        return t.shape == ShapeType::Sphere || t.shape == ShapeType::Capsule;
    });
    r.Meta(&TriggerComponent::halfHeight).Range(0.001f, 1000.f).VisibleIf([](const TriggerDesc& t) {
        return t.shape == ShapeType::Capsule;
    });
    r.Meta(&TriggerComponent::offset).Tooltip(
        "Volume centre relative to the entity, in metres, turning with it (scale doesn't apply)");
    r.Meta(&TriggerComponent::reportDynamic).Tooltip("Report props and other bodies on the Dynamic layer");
    r.Meta(&TriggerComponent::reportCharacters).Tooltip("Report the player and anything else on the Character layer");
    r.Meta(&TriggerComponent::reportEnemies).Tooltip("Report anything on the Enemy layer");
}