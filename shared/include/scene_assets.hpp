#pragma once

#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

// ── SceneAssets ────────────────────────────────────────────────────────────
//
// Makes sure every asset a scene refers to is (or will be) loaded: each
// entity's mesh, and the texture of every material in the registry.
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

    void EnsureLoaded(IScene* scene, const MaterialRegistry* materials, MeshRegistry* meshes,
                      TextureRegistry* textures);

} // namespace SceneAssets
