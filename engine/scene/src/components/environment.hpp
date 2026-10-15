#pragma once

#include "../native_component.hpp"
#include "lighting.hpp"

// -- nox.Environment (Lighting, step 4) -------------------------------------
// Scene-wide lighting settings on one entity: hemisphere ambient (sky and
// ground colours) and the camera exposure. The struct and its name live in
// lighting.hpp (EnvironmentDesc); this header adds the field list, metadata
// and the native-table entry. With several, RenderSystem uses the one with
// the lowest EntityID; with none, EnvironmentDesc's defaults.
//
// A component rather than scene-level data in .noxscene: Inspector editing,
// undo and saving come for free, and IBL, sky and fog settings land here later.
//
// Order 72: after the lights.

NOX_ENGINE_COMPONENT_FIELDS(EnvironmentComponent, 72, skyColor, groundColor, ambientIntensity, exposure)
NOX_META(EnvironmentComponent) {
    r.Icon("globe");
    r.Meta(&EnvironmentComponent::skyColor).Color().Tooltip("Ambient light on surfaces facing up");
    r.Meta(&EnvironmentComponent::groundColor).Color().Tooltip("Ambient light on surfaces facing down");
    r.Meta(&EnvironmentComponent::ambientIntensity).Range(0.f, 100.f).Tooltip("Multiplier on both ambient colours");
    r.Meta(&EnvironmentComponent::exposure).Range(-16.f, 16.f)
        .Tooltip("Camera exposure in EV (stops): +1 doubles the brightness, -1 halves it");
}