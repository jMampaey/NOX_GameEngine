#pragma once

#include "../native_component.hpp"
#include "lighting.hpp"

// -- nox.PointLight (Lighting, step 4) --------------------------------------
// Light from the entity's world position in every direction, falling off to
// exactly zero at `range`. The struct and its name live in lighting.hpp
// (PointLightDesc); this header adds the field list, metadata and the
// native-table entry. Up to 64 are used per view (the nearest ones the view
// can see).
//
// Order 71: right after nox.DirectionalLight.

NOX_ENGINE_COMPONENT_FIELDS(PointLightComponent, 71, color, intensity, range)
NOX_META(PointLightComponent) {
    r.Icon("lightbulb");
    r.Meta(&PointLightComponent::color).Color().Tooltip("Light colour (alpha is ignored)");
    r.Meta(&PointLightComponent::intensity).Range(0.f, 1000.f).Tooltip("Multiplier on the colour");
    r.Meta(&PointLightComponent::range).Range(0.01f, 10000.f).Tooltip("Metres; no light at all beyond it");
}