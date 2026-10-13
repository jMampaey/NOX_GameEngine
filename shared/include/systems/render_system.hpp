#pragma once

#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

/// @file
/// RenderSystem: draws every entity with a mesh.

/// Draws every entity that has a MeshComponent.
///
/// For each entity it takes the world transform from the scene, looks up the
/// mesh handle by AssetID, and resolves the material asset through the
/// MaterialRegistry (its texture looked up by AssetID too), with the entity's
/// tint override folded in (Math::CombineTint).
///
/// - An entity without a MeshComponent isn't drawn.
/// - A mesh that isn't loaded (not requested yet, not cooked yet, or an asset
///   that no longer exists) is skipped silently, with no error per frame.
/// - An entity without a material draws with the white fallback.
///
/// The editor calls this every frame, in every mode, so the scene is visible
/// while editing, not only while a game runs. It only draws; loading is
/// SceneAssets' job.
///
/// Part of engine.systems.objects (editor, tests and game.exe).
namespace RenderSystem {

    /// Draws every entity with a mesh into the open view.
    ///
    /// Call between IRenderer::BeginView and IRenderer::EndView (or
    /// BeginOffscreen / EndOffscreen), after SetCamera.
    /// @param scene     Scene to draw.
    /// @param meshes    Mesh registry to look handles up in.
    /// @param materials Material registry to resolve materials with.
    /// @param textures  Texture registry for the materials' textures.
    /// @param renderer  Renderer to draw with.
    void Draw(IScene* scene, const MeshRegistry* meshes, const MaterialRegistry* materials,
              const TextureRegistry* textures, IRenderer* renderer);

} // namespace RenderSystem