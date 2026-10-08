#pragma once

#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

// ── RenderSystem ───────────────────────────────────────────────────────────
//
// Draws every entity that has a MeshComponent: world transform from the
// scene, mesh handle looked up by AssetID, material asset resolved through
// the MaterialRegistry by AssetID (its texture looked up by AssetID too) with
// the entity's tint override folded in (Math::CombineTint).
//
//   - An entity without a MeshComponent isn't drawn.
//   - A mesh that isn't loaded (not requested yet, not cooked yet, or an
//     asset that no longer exists) is skipped silently — no error per frame.
//   - An entity without a material draws with the white fallback.
//
// The editor calls this every frame, in every mode, between BeginOffscreen and
// EndOffscreen: the scene is visible while editing, not only while a game runs.
// It only draws; loading is SceneAssets' job.
//
// Part of engine.systems.objects (editor + tests only).

namespace RenderSystem {

    void Draw(IScene* scene, const MeshRegistry* meshes, const MaterialRegistry* materials,
              const TextureRegistry* textures, IRenderer* renderer);

} // namespace RenderSystem