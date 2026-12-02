#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.Material ───────────────────────────────────────────────────────────
// Per-entity material assignment.
// material     — the material ASSET (.noxmat, Phase 19); INVALID_ASSET ("(none)")
//                draws with the white fallback. Saved as a UUID like nox.Mesh.
//                (Before scene format v3 this was "handle", an index into the
//                file's materials table — read for migration only.)
// tintOverride — RGBA8 packed multiplier applied on top of the material's tint.
//                0xFFFFFFFF (white) = no override, the material's tint as-is.

struct MaterialComponent {
    AssetID  material     = INVALID_ASSET;
    uint32_t tintOverride = 0xFFFFFFFF;
};

NOX_ENGINE_COMPONENT(MaterialComponent, "nox.Material", 30, material, tintOverride)
NOX_META(MaterialComponent) {
    r.Icon("palette");
    r.Meta(&MaterialComponent::material).Asset(AssetType::Material);
    r.Meta(&MaterialComponent::tintOverride).Color().Tooltip("Multiplied with the material's own tint");
}