#pragma once

#include "asset_id.hpp"
#include "environment_registry.hpp"

// ── Environment map status (HDR environment maps, step 5) ──────────────────
// What the Inspector says under nox.Environment about its environment map,
// worked out here without ImGui so it is tested (test_environment_editor.cpp).
// The nox.Environment editor extension (component_extensions.cpp) draws it.
//
// EngineHost requests the scene's map when it changes and loads it at the
// next FlushAssets, so a map picked this frame reads NotLoaded for one frame
// before Loading / Loaded: not worth a special case.

enum class EnvironmentMapState {
    None,      // no map set: the hemisphere (Sky / Ground Color) lights the scene
    Loading,   // requested, loads at the next FlushPending
    Loaded,    // on the GPU (a pending hot reload keeps the old one until then)
    NotLoaded, // the load failed (not cooked yet, cook failed, bad file) or nothing asked for it
};

/// The state of @p map in @p environments. Without a registry, a set map is NotLoaded.
inline EnvironmentMapState EnvironmentMapStateOf(const AssetID& map, const EnvironmentRegistry* environments) {
    if (!map.IsValid()) return EnvironmentMapState::None;
    if (!environments) return EnvironmentMapState::NotLoaded;
    if (environments->Get(map) != INVALID_ENVIRONMENT) return EnvironmentMapState::Loaded;
    if (environments->IsPending(map)) return EnvironmentMapState::Loading;
    return EnvironmentMapState::NotLoaded;
}