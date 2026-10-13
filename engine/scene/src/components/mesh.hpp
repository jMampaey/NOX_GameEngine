#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.Mesh ───────────────────────────────────────────────────────────────
// The mesh asset an entity draws. An AssetID, not a MeshHandle: handles
// change on every hot reload, the asset's identity never does. An invalid ID
// ("(none)" in the Inspector) draws nothing: GetMesh reports it as no mesh.

struct MeshComponent {
    AssetID mesh = INVALID_ASSET;
};

NOX_ENGINE_COMPONENT(MeshComponent, "nox.Mesh", 20, mesh)
NOX_META(MeshComponent) {
    r.Icon("box");
    r.Meta(&MeshComponent::mesh).Asset(AssetType::Mesh);
}