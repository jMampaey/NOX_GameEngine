#pragma once

#include "../native_component.hpp"
#include "lighting.hpp"

// -- nox.DirectionalLight (Lighting, step 4) --------------------------------
// A sun: light along the entity's local -Z axis (rotate the entity to aim
// it). The struct and its name live in lighting.hpp (DirectionalLightDesc),
// so RenderSystem and game.dll can Get<> it; this header adds the field list,
// metadata and the native-table entry. With several, RenderSystem uses the
// one with the lowest EntityID.
//
// Order 70: after nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(DirectionalLightComponent, 70, color, intensity)
NOX_META(DirectionalLightComponent) {
    r.Icon("sun");
    r.Meta(&DirectionalLightComponent::color).Color().Tooltip("Light colour (alpha is ignored)");
    r.Meta(&DirectionalLightComponent::intensity).Range(0.f, 1000.f).Tooltip("Multiplier on the colour");
}