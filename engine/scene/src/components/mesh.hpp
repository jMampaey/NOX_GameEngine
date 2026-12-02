#pragma once

#include "../native_component.hpp"
#include "mesh_component.hpp"

// ── nox.Mesh ───────────────────────────────────────────────────────────────
// The mesh asset an entity draws. The struct and its name live in
// mesh_component.hpp (MeshComponent), so RenderSystem can Get<> it to read
// castShadows; this header adds the field list, metadata and the
// native-table entry. An invalid ID ("(none)" in the Inspector) draws
// nothing: GetMesh reports it as no mesh.
//
// castShadows (roadmap: Shadows, step 2): on by default, so scenes saved
// before the field existed cast shadows.

NOX_ENGINE_COMPONENT_FIELDS(MeshComponent, 20, mesh, castShadows)
NOX_META(MeshComponent) {
    r.Icon("box");
    r.Meta(&MeshComponent::mesh).Asset(AssetType::Mesh);
    r.Meta(&MeshComponent::castShadows).Tooltip("Casts a shadow from the directional light. It still receives shadows");
}