#pragma once

#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

// ── SceneAssets ────────────────────────────────────────────────────────────
//
// Makes sure every asset a scene refers to is (or will be) loaded: every
// AssetID field of every component (Phase 19: generic, so game components'
// asset fields count too), routed by the field's asset type. A material's
// texture follows when the material loads (MaterialRegistry::FlushPending).
//
// It doesn't load anything itself — it Requests the IDs, and the registries
// load them at their next FlushPending. That keeps all GPU uploads at the one
// safe point in the frame (outside BeginOffscreen / EndOffscreen), so this can
// be called from anywhere on the main thread: after a scene load, after an
// inspector change, after Stop. Already-loaded IDs are left alone, so calling
// it again is cheap.
//
// Nothing is ever unloaded here: assets stay resident until the registries
// shut down (reference counting is out of scope for Phase 14).
//
// Part of engine.systems.objects (editor + tests only).

namespace SceneAssets {

    // Any registry may be null (its assets are skipped)
    void EnsureLoaded(IScene* scene, MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures);

} // namespace SceneAssets