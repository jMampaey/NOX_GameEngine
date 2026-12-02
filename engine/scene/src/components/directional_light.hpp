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
// Shadows (roadmap: Shadows, step 2): castShadows and the two biases. The
// biases only show (and are only saved) while the light casts shadows;
// scenes saved before they existed load with the defaults.
//
// Order 70: after nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(DirectionalLightComponent, 70, color, intensity, castShadows, depthBias, normalBias)
NOX_META(DirectionalLightComponent) {
    r.Icon("sun");
    r.Meta(&DirectionalLightComponent::color).Color().Tooltip("Light colour (alpha is ignored)");
    r.Meta(&DirectionalLightComponent::intensity).Range(0.f, 1000.f).Tooltip("Multiplier on the colour");
    r.Meta(&DirectionalLightComponent::castShadows)
        .Tooltip("Cast shadows (needs shadows on in Project Settings > Rendering)");
    r.Meta(&DirectionalLightComponent::depthBias)
        .Range(0.f, 10.f)
        .Tooltip("Shadow-map texels towards the light. Raise against stripes on lit surfaces (acne); "
                 "too much detaches shadows from their casters")
        .VisibleIf([](const DirectionalLightDesc& l) { return l.castShadows; });
    r.Meta(&DirectionalLightComponent::normalBias)
        .Range(0.f, 10.f)
        .Tooltip("Shadow-map texels along the surface normal. Raise against acne on surfaces at a grazing angle")
        .VisibleIf([](const DirectionalLightDesc& l) { return l.castShadows; });
}