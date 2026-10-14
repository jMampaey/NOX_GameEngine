#pragma once

#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "lighting.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

#include <cstdint>
#include <vector>

/// @file
/// RenderSystem: lights the frame and draws every entity with a mesh.

/// Lights the frame from the scene's lights and draws every entity that has
/// a MeshComponent.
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

    /// What CollectLighting found, beyond the lighting itself: more than one
    /// directional light or environment means all but one are ignored, which
    /// the editor reports.
    struct LightingCounts {
        uint32_t directionalLights = 0; ///< nox.DirectionalLight components in the scene.
        uint32_t pointLights       = 0; ///< nox.PointLight components in the scene.
        uint32_t environments      = 0; ///< nox.Environment components in the scene.
    };

    /// Builds the frame's lighting from the scene, in world space.
    ///
    /// - Directional light: the nox.DirectionalLight with the lowest EntityID;
    ///   its direction is the entity's world -Z axis.
    /// - Environment: the nox.Environment with the lowest EntityID, or
    ///   EnvironmentDesc's defaults when there is none.
    /// - Point lights: every nox.PointLight at its entity's world position, in
    ///   EntityID order. The renderer culls them per view.
    /// @param scene            Scene to read.
    /// @param[out] pointLights Storage for the point lights; @p out points into
    ///                         it, so it must outlive every use of @p out.
    /// @param[out] out         Receives the lighting.
    /// @return How many of each light component the scene has.
    LightingCounts CollectLighting(IScene* scene, std::vector<PointLight>* pointLights, SceneLighting* out);

    /// Sets the frame's lighting (CollectLighting, IRenderer::SetLighting) and
    /// draws every entity with a mesh into the open view.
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