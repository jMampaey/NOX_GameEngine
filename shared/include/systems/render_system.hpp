#pragma once

#include "animation_playback.hpp"
#include "environment_registry.hpp"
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
/// - An animated entity (a pose in AnimationPoses for its mesh's skeleton) is
///   drawn with the pose's skinning matrices (Skeletal animation step 4).
/// - The environment map (nox.Environment) is looked up by AssetID in the
///   EnvironmentRegistry every frame; until it is loaded the frame is lit by
///   the hemisphere.
///
/// The editor calls this every frame, in every mode, so the scene is visible
/// while editing, not only while a game runs. It only draws; loading is
/// SceneAssets' (and EngineHost::FlushAssets') job.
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
    ///   EnvironmentDesc's defaults when there is none. Its environment map is
    ///   given by AssetID (SceneLighting::environmentMap) with its rotation
    ///   in radians; SceneLighting::environment stays INVALID_ENVIRONMENT
    ///   (Draw looks the handle up).
    /// - Point lights: every nox.PointLight at its entity's world position, in
    ///   EntityID order. The renderer culls them per view.
    /// @param scene            Scene to read.
    /// @param[out] pointLights Storage for the point lights; @p out points into
    ///                         it, so it must outlive every use of @p out.
    /// @param[out] out         Receives the lighting.
    /// @return How many of each light component the scene has.
    LightingCounts CollectLighting(IScene* scene, std::vector<PointLight>* pointLights, SceneLighting* out);

    /// The scene's environment map: the environmentMap of the nox.Environment
    /// with the lowest EntityID.
    /// @param scene Scene to read.
    /// @return The asset, or INVALID_ASSET when there is no environment or no map.
    AssetID EnvironmentMapOf(IScene* scene);

    /// Lighting problems the editor warns about (bit flags).
    enum LightingWarning : uint32_t {
        kNoLightingWarning        = 0,
        kSeveralDirectionalLights = 1u << 0, ///< Only the lowest EntityID's light is used.
        kSeveralEnvironments      = 1u << 1, ///< Only the lowest EntityID's environment is used.
    };

    /// Turns per-frame LightingCounts into warnings that fire once: when a
    /// problem starts, not on every frame it lasts. When it goes away (the
    /// extra light is deleted) it is armed again, so adding another one warns
    /// again. Reset() for a new scene, so a scene opened with the problem
    /// warns even if the previous scene had it too.
    class LightingWarningTracker {
    public:
        /// Takes one frame's counts.
        /// @param counts What CollectLighting found this frame.
        /// @return The warnings that started with these counts (LightingWarning flags).
        uint32_t Update(const LightingCounts& counts);

        /// Forgets the current problems: the next Update reports every one it sees.
        void Reset() { m_active = kNoLightingWarning; }

        /// The problems in the counts last passed to Update.
        /// @return LightingWarning flags.
        [[nodiscard]] uint32_t Active() const { return m_active; }

    private:
        uint32_t m_active = kNoLightingWarning;
    };

    /// Sets the frame's lighting (CollectLighting, IRenderer::SetLighting) and
    /// draws every entity with a mesh into the open view.
    ///
    /// Call between IRenderer::BeginView and IRenderer::EndView (or
    /// BeginOffscreen / EndOffscreen), after SetCamera.
    /// @param scene        Scene to draw.
    /// @param meshes       Mesh registry to look handles up in.
    /// @param materials    Material registry to resolve materials with.
    /// @param textures     Texture registry for the materials' textures.
    /// @param renderer     Renderer to draw with.
    /// @param poses        Animated poses (AnimationSystem::Poses()), or null. An entity whose
    ///                     pose is for its mesh's skeleton is drawn with the pose's skinning
    ///                     matrices; every other mesh in its bind pose.
    /// @param environments Registry to look the environment map up in, or null: the frame is
    ///                     then lit by the hemisphere whatever nox.Environment says.
    void Draw(IScene* scene, const MeshRegistry* meshes, const MaterialRegistry* materials,
              const TextureRegistry* textures, IRenderer* renderer, const AnimationPoses* poses = nullptr,
              const EnvironmentRegistry* environments = nullptr);

} // namespace RenderSystem