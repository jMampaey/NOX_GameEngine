#pragma once

#include "component_registry.hpp"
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

// ── EngineHost (Phase 22, Step 2) ──────────────────────────────────────────
//
// The engine modules and their lifetime, shared by every host executable
// (the editor, game.exe, soak tests): which DLLs load, the order they are
// created and initialised in, and the reverse order they shut down in. The
// Phase 9 lesson — anything holding GPU resources goes before the renderer —
// lives here, once.
//
//   Start(desc)               load the DLLs, open the window, Init every module
//   InitAssetRegistries(dir)  point the mesh / texture / material registries
//                             at the cooked-asset folder (absolute path)
//   MakeGameContext()         the context game.dll gets, every pointer filled
//   UpdateInput()             once per frame, right after PollEvents: the
//                             window's input events into engine.input (Phase 28)
//   FlushAssets()             once per frame, before BeginFrame: pending loads
//                             and hot reloads, in the order they depend on
//   Shutdown()                = ShutdownGame + ReleaseAssets + ShutdownModules
//
// Hosts with extra work between those stages (the editor stops its asset
// watcher before the GPU is drained) call the three shutdown stages
// themselves:
//   ShutdownGame()     scripting (and with it game.dll) first, while every
//                      module it may use is alive; checks that no game
//                      component outlived game.dll; clears the components
//   ReleaseAssets()    the registries' GPU resources and debug draw, while
//                      the renderer is alive
//   ShutdownModules()  drains the GPU, then audio, physics, scene, renderer,
//                      input, platform
// Every stage is safe to call twice and after a failed Start.
//
// Part of engine.systems.objects (editor, tests, game.exe). Main thread only.

struct EngineHostDesc {
    const char* windowTitle = "Nox";
    uint32_t    width       = 1280;
    uint32_t    height      = 720;
    bool        maximize    = false; // editor: start maximized, then read the real client size

    vec3 gravity = {0.f, -9.8f, 0.f}; // physics Init; the project's gravity is applied on Play

    bool loadScripting = true; // engine.scripting.dll — the editor's hot reload (game.exe: false, Decision G)
    bool loadDebugDraw = true; // engine.debugdraw.dll — optional: missing or failing only disables it
};

class EngineHost {
public:
    EngineHost() = default;
    ~EngineHost() { Shutdown(); }

    EngineHost(const EngineHost&)            = delete;
    EngineHost& operator=(const EngineHost&) = delete;

    // False if a required module failed; already-started modules are shut
    // down again by Shutdown() / the destructor
    bool Start(const EngineHostDesc& desc);

    void InitAssetRegistries(const char* cookedDir);

    [[nodiscard]] GameContext MakeGameContext();

    // The platform's events since the last PollEvents into engine.input.
    // Every frame, even while input is disabled (the editor outside Play), so
    // input knows what is held when it is enabled again.
    void UpdateInput();

    void FlushAssets();

    void ShutdownGame();
    void ReleaseAssets();
    void ShutdownModules();
    void Shutdown();

    // ── Modules (nullptr until Start created them; debugDraw / scripting may stay null)
    [[nodiscard]] IPlatform*  Platform() const { return m_platform; }
    [[nodiscard]] IInput*     Input() const { return m_input; }
    [[nodiscard]] IRenderer*  Renderer() const { return m_renderer; }
    [[nodiscard]] IScene*     Scene() const { return m_scene; }
    [[nodiscard]] IPhysics*   Physics() const { return m_physics; }
    [[nodiscard]] IAudio*     Audio() const { return m_audio; }
    [[nodiscard]] IDebugDraw* DebugDraw() const { return m_debugDraw; }
    [[nodiscard]] IScripting* Scripting() const { return m_scripting; }

    // Client size of the window after Start (after maximizing, if asked)
    [[nodiscard]] uint32_t Width() const { return m_width; }
    [[nodiscard]] uint32_t Height() const { return m_height; }

    // ── Engine-owned systems
    EventBus          eventBus;
    MeshRegistry      meshes;
    TextureRegistry   textures;
    MaterialRegistry  materials;  // material assets (Phase 19), keyed by AssetID
    ComponentRegistry components; // the engine's, plus game.dll's while it is loaded (Phase 17)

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
};