#pragma once

#include "../native_component.hpp"
#include "lighting.hpp"

// -- nox.Environment (Lighting, step 4; HDR environment maps, step 3) --------
// Scene-wide lighting settings on one entity: the ambient light (an
// environment map, or the sky / ground hemisphere without one) and the
// camera exposure. The struct and its name live in lighting.hpp
// (EnvironmentDesc); this header adds the field list, metadata and the
// native-table entry. With several, RenderSystem uses the one with the
// lowest EntityID; with none, EnvironmentDesc's defaults.
//
// A component rather than scene-level data in .noxscene: Inspector editing,
// undo and saving come for free. Scenes saved before the environment-map
// fields existed load with their defaults (no map: the hemisphere, as before).
//
// Order 72: after the lights.

NOX_ENGINE_COMPONENT_FIELDS(EnvironmentComponent, 72, skyColor, groundColor, ambientIntensity, exposure,
                            environmentMap, iblIntensity, skyIntensity, rotation, showSky)
NOX_META(EnvironmentComponent) {
    r.Icon("globe");
    r.Meta(&EnvironmentComponent::skyColor).Color().Tooltip("Ambient light on surfaces facing up (no environment map)");
    r.Meta(&EnvironmentComponent::groundColor).Color().Tooltip("Ambient light on surfaces facing down (no environment map)");
    r.Meta(&EnvironmentComponent::ambientIntensity).Range(0.f, 100.f)
        .Tooltip("Multiplier on both ambient colours (no environment map)");
    r.Meta(&EnvironmentComponent::exposure).Range(-16.f, 16.f)
        .Tooltip("Camera exposure in EV (stops): +1 doubles the brightness, -1 halves it");
    r.Meta(&EnvironmentComponent::environmentMap).Asset(AssetType::Environment)
        .Tooltip("An HDR image (.hdr) that lights the scene and is its sky. None: the sky and ground colours");
    r.Meta(&EnvironmentComponent::iblIntensity).Range(0.f, 100.f)
        .Tooltip("Multiplier on the environment map's light: diffuse and reflections");
    r.Meta(&EnvironmentComponent::skyIntensity).Range(0.f, 100.f)
        .Tooltip("Multiplier on the visible sky only; the lighting stays as it is");
    r.Meta(&EnvironmentComponent::rotation).Range(-360.f, 360.f)
        .Tooltip("Degrees around the world up axis: turns the environment map, and its sun, around the scene");
    r.Meta(&EnvironmentComponent::showSky).Tooltip("Draw the environment map behind the scene");
}