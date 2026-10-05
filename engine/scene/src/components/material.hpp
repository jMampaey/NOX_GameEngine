#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.Material ───────────────────────────────────────────────────────────
// Per-entity material assignment.
// handle       — MaterialHandle into MaterialRegistry; INVALID_MATERIAL ("(none)")
//                draws with the white fallback. Saved as an index into the scene
//                file's materials table (.Material(), Phase 17 Step 5a).
// tintOverride — RGBA8 packed multiplier applied on top of the asset's base tint.
//                0xFFFFFFFF (white) = no override, asset tint is used as-is.

struct MaterialComponent {
    MaterialHandle handle       = INVALID_MATERIAL;
    uint32_t       tintOverride = 0xFFFFFFFF;
};

NOX_ENGINE_COMPONENT(MaterialComponent, "nox.Material", 30, handle, tintOverride)
NOX_META(MaterialComponent) {
    r.Meta(&MaterialComponent::handle).Material();
    r.Meta(&MaterialComponent::tintOverride).Color().Tooltip("Multiplied with the material's own tint");
}