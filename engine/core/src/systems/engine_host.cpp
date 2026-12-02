#include "engine_host.hpp"
#include "log.hpp"
#include "render_system.hpp" // EnvironmentMapOf

// ── Start ──────────────────────────────────────────────────────────────────

bool EngineHost::LoadModules(const EngineHostDesc& desc) {
    if (!m_platformMod.Load("engine.platform.dll", "CreatePlatform", "DestroyPlatform")) return false;
    if (!m_inputMod.Load("engine.input.dll", "CreateInput", "DestroyInput")) return false;
    if (!m_rendererMod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer")) return false;
    if (!m_sceneMod.Load("engine.scene.dll", "CreateScene", "DestroyScene")) return false;
    if (desc.loadScripting && !m_scriptingMod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"))
        return false;
    if (!m_physicsMod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics")) return false;
    if (!m_audioMod.Load("engine.audio.dll", "CreateAudio", "DestroyAudio")) return false;

    // Optional: every user null-checks debug draw, and game code checks
    // GameContext::debugDraw before using it
    if (desc.loadDebugDraw && !m_debugDrawMod.Load("engine.debugdraw.dll", "CreateDebugDraw", "DestroyDebugDraw"))
        Log::Warning("engine.debugdraw.dll not loaded - debug drawing disabled");
    return true;
}

bool EngineHost::Start(const EngineHostDesc& desc) {
    if (!LoadModules(desc)) return false;

    // ── Platform / window
    m_platform = m_platformMod.Create();
    if (!m_platform || !m_platform->OpenWindow(desc.windowTitle, desc.width, desc.height)) {
        Log::Error("Failed to open window");
        return false;
    }
    m_width  = desc.width;
    m_height = desc.height;

    const HWND hwnd = static_cast<HWND>(m_platform->GetWindowHandle());
    if (desc.maximize) {
        // Read the new client size so the renderer is created at the
        // maximized size instead of resizing on the first frame
        ShowWindow(hwnd, SW_MAXIMIZE);
        if (RECT client; GetClientRect(hwnd, &client)) {
            m_width  = static_cast<uint32_t>(client.right - client.left);
            m_height = static_cast<uint32_t>(client.bottom - client.top);
        }
    }

    // ── Input (Phase 28): actions from the platform's events and the gamepad.
    // No bindings yet: the host applies the project's (ProjectSettings::ApplyInputBindings)
    m_input = m_inputMod.Create();
    if (!m_input || !m_input->Init()) {
        Log::Error("Failed to init input");
        return false;
    }
    m_inputReady = true;

    // ── Renderer
    m_renderer = m_rendererMod.Create();
    if (!m_renderer || !m_renderer->Init(hwnd, m_width, m_height)) {
        Log::Error("Failed to init renderer");
        return false;
    }
    m_rendererReady = true;

    // ── Scene
    m_scene = m_sceneMod.Create();
    if (!m_scene) {
        Log::Error("Failed to create the scene");
        return false;
    }
    m_scene->Init();
    m_sceneReady = true;
    // The serializer reads and writes generic components through it (Phase 17)
    m_scene->SetComponentRegistry(&components);
    // The engine's components first — before any scene is opened and before
    // game.dll registers its own, so they come first in the registry's order
    m_scene->RegisterComponents(components);

    // ── Physics
    m_physics = m_physicsMod.Create();
    if (!m_physics || !m_physics->Init(desc.gravity)) {
        Log::Error("Failed to init physics");
        return false;
    }
    m_physicsReady = true;

    // ── Audio (no output device is not a failure: it runs silent)
    m_audio = m_audioMod.Create();
    if (!m_audio || !m_audio->Init(1.0f)) {
        Log::Error("Failed to init audio");
        return false;
    }
    m_audioReady = true;

    // ── Debug draw (optional) — needs renderer and physics; created before
    // the game so game.dll receives it through GameContext
    if (m_debugDrawMod.Valid()) {
        m_debugDraw = m_debugDrawMod.Create();
        if (m_debugDraw && !m_debugDraw->Init(m_renderer, m_physics)) {
            Log::Warning("Debug draw failed to init - debug drawing disabled");
            m_debugDrawMod.Destroy(m_debugDraw);
            m_debugDraw = nullptr;
        }
    }

    // ── Scripting (editor only) — game.dll itself is loaded by the host later
    if (m_scriptingMod.Valid()) {
        m_scripting = m_scriptingMod.Create();
        if (m_scripting) m_scripting->Init();
    }

    return true;
}

void EngineHost::InitAssetRegistries(const char* cookedDir) {
    meshes.Init(cookedDir);
    textures.Init(cookedDir);
    materials.Init(cookedDir);
    environments.Init(cookedDir);
    skeletons.Init(cookedDir);
    clips.Init(cookedDir);
    animation.Init(&meshes, &skeletons, &clips, &eventBus);
    m_assetsReady = true;
}

GameContext EngineHost::MakeGameContext() {
    GameContext ctx;
    ctx.scene            = m_scene;
    ctx.physics          = m_physics;
    ctx.audio            = m_audio;
    ctx.renderer         = m_renderer;
    ctx.eventBus         = &eventBus;
    ctx.meshRegistry     = &meshes;
    ctx.textureRegistry  = &textures;
    ctx.materialRegistry = &materials;
    ctx.debugDraw        = m_debugDraw;
    ctx.components       = &components;
    ctx.input            = m_input;
    return ctx;
}

void EngineHost::UpdateInput() {
    if (!m_input || !m_inputReady || !m_platform) return;
    const InputEvent* events = nullptr;
    const uint32_t    count  = m_platform->GetInputEvents(&events);
    m_input->Update(events, count);
}

void EngineHost::FlushAssets() {
    if (!m_renderer || !m_assetsReady) return;
    // Before BeginFrame: destroying old handles while command recording is in
    // progress hangs the device. Materials before textures: a loaded material
    // requests the texture it uses, which then loads in the same frame.
    meshes.FlushPending(m_renderer, &materials);
    materials.FlushPending(&textures);
    textures.FlushPending(m_renderer);
    // The scene's environment map, whoever set it (scene load, Inspector,
    // Stop, game code). Requested when it changes: a failed load is then not
    // retried every frame; a re-cook still reloads it (AssetReloader)
    if (const AssetID map = RenderSystem::EnvironmentMapOf(m_scene); !(map == m_requestedEnvironment)) {
        m_requestedEnvironment = map;
        if (map.IsValid()) environments.Request(map);
    }
    environments.FlushPending(m_renderer);
    // CPU only: requested by the animation update, used from the next frame
    skeletons.FlushPending();
    clips.FlushPending();
}

// ── Shutdown ───────────────────────────────────────────────────────────────

void EngineHost::ShutdownGame() {
    if (m_scripting) {
        // First, while every module game.dll may use is alive
        m_scripting->Shutdown();
        m_scriptingMod.Destroy(m_scripting);
        m_scripting = nullptr;
    }

    // Unloading game.dll must have removed its components. Anything left
    // points into freed memory, so only count them — reading the name could crash.
    uint32_t leftover = 0;
    for (uint32_t i = 0; i < components.Count(); ++i)
        if (components.OwnerAt(i) == ComponentOwner::Game) ++leftover;
    if (leftover > 0) Log::Error("{} game component(s) still registered after game.dll unloaded", leftover);
    components.Clear();
}

void EngineHost::ReleaseAssets() {
    // The scene's assets: released while the renderer is still alive
    if (m_assetsReady) {
        animation.Clear(); // poses point at nothing, but drop them with the data
        meshes.Shutdown(m_renderer);
        textures.Shutdown(m_renderer);
        environments.Shutdown(m_renderer);
        m_requestedEnvironment = INVALID_ASSET; // the next FlushAssets requests it again
        materials.Shutdown();
        skeletons.Shutdown();
        clips.Shutdown();
        m_assetsReady = false;
    }

    // Debug draw holds renderer / physics pointers: before either goes, and
    // after game.dll can no longer queue shapes into it
    if (m_debugDraw) {
        m_debugDraw->Shutdown();
        m_debugDrawMod.Destroy(m_debugDraw);
        m_debugDraw = nullptr;
    }
}

void EngineHost::ShutdownModules() {
    // Flush the GPU before releasing anything else
    if (m_renderer && m_rendererReady) {
        m_renderer->Shutdown();
        m_rendererReady = false;
    }

    if (m_audio) {
        if (m_audioReady) m_audio->Shutdown();
        m_audioMod.Destroy(m_audio);
        m_audio      = nullptr;
        m_audioReady = false;
    }

    if (m_physics) {
        if (m_physicsReady) m_physics->Shutdown();
        m_physicsMod.Destroy(m_physics);
        m_physics      = nullptr;
        m_physicsReady = false;
    }

    if (m_scene) {
        if (m_sceneReady) m_scene->Shutdown();
        m_sceneMod.Destroy(m_scene);
        m_scene      = nullptr;
        m_sceneReady = false;
    }

    if (m_renderer) {
        m_rendererMod.Destroy(m_renderer);
        m_renderer = nullptr;
    }

    // Input reads the platform's events: before the platform goes
    if (m_input) {
        if (m_inputReady) m_input->Shutdown();
        m_inputMod.Destroy(m_input);
        m_input      = nullptr;
        m_inputReady = false;
    }

    if (m_platform) {
        m_platform->Shutdown();
        m_platformMod.Destroy(m_platform);
        m_platform = nullptr;
    }
}

void EngineHost::Shutdown() {
    ShutdownGame();
    ReleaseAssets();
    ShutdownModules();
}