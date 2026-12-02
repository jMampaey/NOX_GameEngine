#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.Transform ──────────────────────────────────────────────────────────
// Local position, rotation (Euler degrees) and scale. Every entity has one.

struct TransformComponent {
    vec3 position = {0.0f, 0.0f, 0.0f};
    vec3 rotation = {0.0f, 0.0f, 0.0f}; // Euler degrees
    vec3 scale    = {1.0f, 1.0f, 1.0f};
};

NOX_REQUIRED_ENGINE_COMPONENT(TransformComponent, "nox.Transform", 10, position, rotation, scale)
NOX_META(TransformComponent) {
    r.Icon("move-3d");
    r.Meta(&TransformComponent::rotation).Angle();
}