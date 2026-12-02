#pragma once

#include "animation_assets.hpp"
#include "animation_system.hpp"
#include "component_registry.hpp"
#include "environment_registry.hpp"
#include "event_bus.hpp"
#include "game_context.hpp"
#include "i_audio.hpp"
#include "i_debug_draw.hpp"
#include "i_input.hpp"
#include "i_physics.hpp"
#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "i_scripting.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "module_loader.hpp"
#include "texture_registry.hpp"

/// @file
/// Module lifetime shared by every host executable (editor, game.exe, soak tests).

/// Startup settings for EngineHost::Start.
struct EngineHostDesc {
    const char* windowTitle = "Nox"; ///< Window title.
    uint32_t    width       = 1280;  ///< Initial client width in pixels.
    uint32_t    height      = 720;   ///< Initial client height in pixels.
    bool        maximize    = false; ///< Start maximized (editor); the real size is then read back.

    /// Gravity for physics Init. The project's gravity is applied separately on Play.
    vec3 gravity = {0.f, -9.8f, 0.f};

    /// Load engine.scripting.dll for game.dll hot reload. The editor uses it; game.exe doesn't.
    bool loadScripting = true;
    /// Load engine.debugdraw.dll. Optional: missing or failing only disables it.
    bool loadDebugDraw = true;
};

/// The engine modules and their lifetime, shared by every host executable.
///
/// Decides which DLLs load, the order they are created and initialised in,
/// and the reverse order they shut down in. The rule that anything holding
/// GPU resources goes before the renderer lives here, once.
///
/// ## Typical use
/// | Call                    | When                                                    |
/// |-------------------------|---------------------------------------------------------|
/// | Start()                 | Load the DLLs, open the window, Init every module       |
/// | InitAssetRegistries()   | Point the asset registries at the cooked-asset folder   |
/// | MakeGameContext()       | Build the context for game.dll                          |
/// | UpdateInput()           | Once per frame, right after IPlatform::PollEvents       |
/// | FlushAssets()           | Once per frame, before IRenderer::BeginFrame            |
/// | Shutdown()              | ShutdownGame() + ReleaseAssets() + ShutdownModules()    |
///
/// Hosts with extra work between the shutdown stages (the editor stops its
/// asset watcher before the GPU is drained) call the three stages themselves.
/// Every stage is safe to call twice and after a failed Start().
///
/// Part of engine.systems.objects (editor, tests, game.exe). Main thread only.
class EngineHost {
public:
    EngineHost() = default;

    /// Calls Shutdown().
    ~EngineHost() { Shutdown(); }

    EngineHost(const EngineHost&)            = delete;
    EngineHost& operator=(const EngineHost&) = delete;

    /// Loads the module DLLs, opens the window and initialises every module.
    /// @param desc Startup settings.
    /// @return False if a required module failed. Modules that did start are
    ///         shut down again by Shutdown() or the destructor.
    bool Start(const EngineHostDesc& desc);

    /// Points the mesh, texture, material, skeleton and clip registries at the
    /// cooked-asset folder, and connects #animation to them.
    /// @param cookedDir Absolute path to the cooked assets.
    void InitAssetRegistries(const char* cookedDir);

    /// Builds the context game.dll receives.
    /// @return A context with every pointer filled (debugDraw may be null).
    [[nodiscard]] GameContext MakeGameContext();

    /// Feeds the platform's events since the last PollEvents into engine.input.
    ///
    /// Call every frame, even while input is disabled (the editor outside
    /// Play), so input knows what is held when it is enabled again.
    void UpdateInput();

    /// Processes pending asset loads and hot reloads, in dependency order.
    ///
    /// Call once per frame, before IRenderer::BeginFrame.
    void FlushAssets();

    /// @name Shutdown stages
    /// @{

    /// Shuts down scripting (and with it game.dll) first, while every module
    /// it may use is still alive.
    ///
    /// Checks that no game component outlived game.dll, then clears the components.
    void ShutdownGame();

    /// Releases the registries' GPU resources and debug draw, while the renderer is alive.
    void ReleaseAssets();

    /// Drains the GPU, then shuts down audio, physics, scene, renderer, input and platform.
    void ShutdownModules();

    /// ShutdownGame(), ReleaseAssets() and ShutdownModules(), in that order.
    void Shutdown();

    /// @}

    /// @name Modules
    /// Null until Start() created them. DebugDraw() and Scripting() may stay null.
    /// @{

    /// @return The platform module.
    [[nodiscard]] IPlatform*  Platform() const { return m_platform; }
    /// @return The input module.
    [[nodiscard]] IInput*     Input() const { return m_input; }
    /// @return The renderer.
    [[nodiscard]] IRenderer*  Renderer() const { return m_renderer; }
    /// @return The scene module.
    [[nodiscard]] IScene*     Scene() const { return m_scene; }
    /// @return The physics module.
    [[nodiscard]] IPhysics*   Physics() const { return m_physics; }
    /// @return The audio module.
    [[nodiscard]] IAudio*     Audio() const { return m_audio; }
    /// @return The debug draw module, or null if it isn't loaded.
    [[nodiscard]] IDebugDraw* DebugDraw() const { return m_debugDraw; }
    /// @return The scripting module, or null if it isn't loaded.
    [[nodiscard]] IScripting* Scripting() const { return m_scripting; }

    /// @}

    /// @name Window size
    /// Client size after Start() (after maximizing, if asked).
    /// @{

    /// @return Client width in pixels.
    [[nodiscard]] uint32_t Width() const { return m_width; }
    /// @return Client height in pixels.
    [[nodiscard]] uint32_t Height() const { return m_height; }

    /// @}

    /// @name Engine-owned systems
    /// @{
    EventBus              eventBus;   ///< Engine-wide events.
    MeshRegistry          meshes;     ///< Loaded meshes.
    TextureRegistry       textures;   ///< Loaded textures.
    MaterialRegistry      materials;  ///< Material assets, keyed by AssetID.
    EnvironmentRegistry   environments; ///< Environment maps (.noxenv); the scene's is requested every frame.
    SkeletonRegistry      skeletons;  ///< Loaded skeletons (.noxskel).
    AnimationClipRegistry clips;      ///< Loaded animation clips (.noxanim).
    /// The animation update and the poses. Give it to PlaySession::SetAnimation.
    AnimationSystem       animation;
    ComponentRegistry     components; ///< The engine's components, plus game.dll's while it is loaded.
    /// @}

private:
    bool LoadModules(const EngineHostDesc& desc);

    ScopedModule<IPlatform>  m_platformMod;
    ScopedModule<IInput>     m_inputMod;
    ScopedModule<IRenderer>  m_rendererMod;
    ScopedModule<IScene>     m_sceneMod;
    ScopedModule<IScripting> m_scriptingMod;
    ScopedModule<IPhysics>   m_physicsMod;
    ScopedModule<IAudio>     m_audioMod;
    ScopedModule<IDebugDraw> m_debugDrawMod;

    IPlatform*  m_platform  = nullptr;
    IInput*     m_input     = nullptr;
    IRenderer*  m_renderer  = nullptr;
    IScene*     m_scene     = nullptr;
    IScripting* m_scripting = nullptr;
    IPhysics*   m_physics   = nullptr;
    IAudio*     m_audio     = nullptr;
    IDebugDraw* m_debugDraw = nullptr;

    // Which modules got past Init — only those are shut down
    bool m_inputReady    = false;
    bool m_rendererReady = false;
    bool m_physicsReady  = false;
    bool m_audioReady    = false;
    bool m_sceneReady    = false;
    bool m_assetsReady   = false;

    uint32_t m_width  = 0;
    uint32_t m_height = 0;

    // The environment map last requested (FlushAssets): requested again only when the scene's changes
    AssetID m_requestedEnvironment;
};