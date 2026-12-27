// ── nox_game.exe (Phase 22, Step 3) ────────────────────────────────────────
//
// The standalone game: no editor, no ImGui, no asset cooking, no hot reload.
//
//   1. Project settings from project.noxproject (next to the exe, or --project)
//   2. Engine modules through EngineHost, window from the project settings,
//      input bindings and rendering settings from the project settings
//   3. game.dll loaded directly (Decision G) — before the scene, so its
//      components are registered when the scene is read (F7)
//   4. The startup scene (or --scene), then a PlaySession: the game plays
//      from the first frame
//   5. Each frame: input, physics + game update + animation + follow cameras,
//      the scene drawn through its primary camera into a view, the view shown
//      in the window (PresentView)
//
// Every path is relative to the content root (the folder holding the project
// file), never to the source tree or the working directory (F10):
//   <root>/project.noxproject, <root>/scenes/..., <root>/assets/<uuid>.*
//
// Command line:
//   --project <file>          project file; its folder is the content root
//   --scene <path>            scene to open instead of the startup scene
//                             (relative to the content root, or absolute)
//   --frames <n>              exit after n frames, exit code 0 (CI smoke test)
//   --debug-draw              load engine.debugdraw.dll and show its output
//   --view-mode <name>        debug view mode: lit (default), base-color,
//                             lighting-only, normals, roughness, metallic, ao,
//                             shadow-cascades ("unlit" still means base-color)
//   --depth-prepass <on|off>  overrides Project Settings > Rendering, for
//                             measuring and CI
//   --shadows <on|off>        overrides Project Settings > Rendering > Shadows
//                             (the other shadow settings stay the project's)
//   --stats                   start with the stats overlay on (F3 toggles it):
//                             FPS, CPU / GPU / physics time, draw calls,
//                             meshes, entities and bodies, top left
//   --plugins                 load the plugin DLLs in game_plugins/ next to the
//                             exe (i_game_plugin.hpp); without it the folder is
//                             ignored
//   --log-file                write everything the game prints to
//                             logs/nox_game.log next to the exe; it starts
//                             empty on every run
//
// Exit codes: 0 success, 1 startup failure (the reason is logged).

#include "engine_host.hpp"
#include "camera_math.hpp"
#include "game_context.hpp"
#include "game_plugins.hpp"
#include "log.hpp"
#include "log_capture.hpp"
#include "play_session.hpp"
#include "project_settings.hpp"
#include "render_system.hpp"
#include "scene_assets.hpp"
#include "scene_serializer.hpp"
#include "settings.hpp"
#include "stats_overlay.hpp"
#include "stats_overlay_switch.hpp"
#include "view_mode.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

// ── Command line ───────────────────────────────────────────────────────────

// --depth-prepass and --shadows: not given (the project decides), on or off
enum class SwitchOption { Project, On, Off };

struct Options {
    std::string  projectFile;     // empty: <exe folder>/project.noxproject
    std::string  scene;           // empty: the project's startup scene
    long long    frames    = -1;  // < 0: run until the window closes
    bool         debugDraw = false;
    bool         stats     = false; // the stats overlay at startup; F3 toggles it
    bool         plugins   = false; // load the DLLs in game_plugins/
    bool         logFile   = false; // write logs/nox_game.log next to the exe
    ViewMode     viewMode  = ViewMode::Lit;
    SwitchOption depthPrepass = SwitchOption::Project;
    SwitchOption shadows      = SwitchOption::Project;
};

constexpr const char* kUsage =
    "Usage: nox_game [--project <file>] [--scene <path>] [--frames <n>] [--debug-draw] "
    "[--view-mode lit|base-color|lighting-only|normals|roughness|metallic|ao|shadow-cascades] "
    "[--depth-prepass on|off] [--shadows on|off] [--stats] [--plugins] [--log-file]";

// "on" or "off" after a switch argument; false (logged) for anything else
bool ParseSwitch(const char* argument, const char* value, SwitchOption& out) {
    if (std::strcmp(value, "on") == 0) out = SwitchOption::On;
    else if (std::strcmp(value, "off") == 0) out = SwitchOption::Off;
    else {
        Log::Error("{}: '{}' is not on or off", argument, value);
        return false;
    }
    return true;
}

bool ParseOptions(const int argc, char** argv, Options& out) {
    for (int i = 1; i < argc; ++i) {
        const char* arg  = argv[i];
        const bool  last = i + 1 >= argc;
        if (std::strcmp(arg, "--project") == 0 && !last) {
            out.projectFile = argv[++i];
        } else if (std::strcmp(arg, "--scene") == 0 && !last) {
            out.scene = argv[++i];
        } else if (std::strcmp(arg, "--frames") == 0 && !last) {
            out.frames = std::atoll(argv[++i]);
            if (out.frames <= 0) {
                Log::Error("--frames needs a positive number");
                return false;
            }
        } else if (std::strcmp(arg, "--debug-draw") == 0) {
            out.debugDraw = true;
        } else if (std::strcmp(arg, "--stats") == 0) {
            out.stats = true;
        } else if (std::strcmp(arg, "--plugins") == 0) {
            out.plugins = true;
        } else if (std::strcmp(arg, "--log-file") == 0) {
            out.logFile = true;
        } else if (std::strcmp(arg, "--view-mode") == 0 && !last) {
            const char* name = argv[++i];
            if (!ViewModeFromName(name, &out.viewMode)) {
                Log::Error("--view-mode: unknown mode '{}' (lit, base-color, lighting-only, normals, roughness, "
                           "metallic, ao or shadow-cascades)",
                           name);
                return false;
            }
        } else if (std::strcmp(arg, "--depth-prepass") == 0 && !last) {
            if (!ParseSwitch(arg, argv[++i], out.depthPrepass)) return false;
        } else if (std::strcmp(arg, "--shadows") == 0 && !last) {
            if (!ParseSwitch(arg, argv[++i], out.shadows)) return false;
        } else {
            Log::Error("Unknown or incomplete argument '{}'", arg);
            Log::Info("{}", kUsage);
            return false;
        }
    }
    return true;
}

// ── Paths ──────────────────────────────────────────────────────────────────

std::filesystem::path ExecutableDirectory() {
    char path[MAX_PATH] = {};
    const DWORD length  = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return std::filesystem::current_path();
    return std::filesystem::path(path).parent_path();
}

// ── Window ─────────────────────────────────────────────────────────────────

// Borderless full screen on the monitor the window is on. The renderer picks
// up the new size through the normal resize path in the frame loop.
void MakeBorderlessFullscreen(const HWND hwnd) {
    MONITORINFO monitor = {};
    monitor.cbSize      = sizeof(monitor);
    if (!GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;

    SetWindowLongPtrA(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    const RECT& r = monitor.rcMonitor;
    SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

bool ClientSize(const HWND hwnd, uint32_t* width, uint32_t* height) {
    RECT client;
    if (!GetClientRect(hwnd, &client)) return false;
    *width  = static_cast<uint32_t>(client.right - client.left);
    *height = static_cast<uint32_t>(client.bottom - client.top);
    return true;
}

    // ── Cursor ─────────────────────────────────────────────────────────────────
    // While the game window has focus (and isn't minimized): the cursor is hidden
    // and kept inside the client area. Mouse look comes from raw input
    // (engine.input), so the cursor's position doesn't matter. Losing focus
    // (Alt+Tab) gives it back at once. ShowCursor is a counter: exactly one
    // FALSE while hidden, one TRUE when released.
    class CursorLock {
public:
    CursorLock() = default;
    ~CursorLock() { Release(); }
    CursorLock(const CursorLock&)            = delete;
    CursorLock& operator=(const CursorLock&) = delete;

    // Once per frame, after PollEvents
    void Update(const HWND hwnd, const bool wanted) {
        const bool lock = wanted && hwnd && GetForegroundWindow() == hwnd && !IsIconic(hwnd);
        if (!lock) {
            Release();
            return;
        }
        // Every frame: the window may have moved, resized or gone full screen
        RECT client = {};
        GetClientRect(hwnd, &client);
        POINT topLeft = {client.left, client.top}, bottomRight = {client.right, client.bottom};
        ClientToScreen(hwnd, &topLeft);
        ClientToScreen(hwnd, &bottomRight);
        const RECT clip = {topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
        ClipCursor(&clip);
        m_clipped = true;
        if (!m_hidden) {
            ShowCursor(FALSE);
            m_hidden = true;
        }
    }

    void Release() {
        if (m_clipped) {
            ClipCursor(nullptr);
            m_clipped = false;
        }
        if (m_hidden) {
            ShowCursor(TRUE);
            m_hidden = false;
        }
    }

private:
    bool m_hidden  = false;
    bool m_clipped = false;
};

// ── The game ───────────────────────────────────────────────────────────────

struct Runtime {
    Options               options;
    std::filesystem::path contentRoot;
    SettingsRegistry      settings;
    EngineHost            host;
    PlaySession           session;

    // game.dll, loaded directly (Decision G). Held through a pointer so it
    // can be freed at the right moment in Shutdown — after its components
    // are unregistered, before the engine modules go.
    std::unique_ptr<ScopedModule<IGameModule>> gameModule;
    IGameModule*                                game = nullptr;

    ViewHandle   view           = INVALID_VIEW;
    bool         warnedNoCamera = false;
    StatsOverlay stats;
    CursorLock   cursor; // Project Settings > Window > lockCursor

    StatsOverlaySwitch statsSwitch{stats}; // whether it's shown: --stats, F3, plugins
    GamePlugins        plugins;            // --plugins

    // ── Startup ────────────────────────────────────────────────────────────

    bool LoadProject() {
        const std::filesystem::path projectFile = options.projectFile.empty()
                                                      ? ExecutableDirectory() / "project.noxproject"
                                                      : std::filesystem::absolute(options.projectFile);
        contentRoot = projectFile.parent_path();

        settings.RegisterAll();
        const SettingsLoadResult loaded =
            SettingsFile::Load(projectFile.string().c_str(), settings, SettingsScope::Project);
        if (!loaded.found) {
            Log::Error("Project file not found: {}", projectFile.string());
            return false;
        }
        Log::Info("Project: {}", projectFile.string());
        return true;
    }

    bool StartEngine() {
        const ProjectWindowSettings& window = settings.Get<ProjectWindowSettings>();

        EngineHostDesc desc;
        desc.windowTitle   = window.title;
        desc.width         = window.width;
        desc.height        = window.height;
        desc.gravity       = settings.Get<ProjectPhysicsSettings>().gravity;
        desc.loadScripting = false; // no hot reload in the runtime (Decision G)
        desc.loadDebugDraw = options.debugDraw;
        if (!host.Start(desc)) return false;

        if (window.fullscreen) MakeBorderlessFullscreen(static_cast<HWND>(host.Platform()->GetWindowHandle()));

        if (IDebugDraw* debugDraw = host.DebugDraw()) debugDraw->GetSettings()->enabled = true;

        host.InitAssetRegistries((contentRoot / "assets").string().c_str());

        // The project's actions and bindings (Phase 28). A binding that can't
        // be read is skipped with a warning; the game still starts.
        std::vector<std::string> warnings;
        const uint32_t actions = ProjectSettings::ApplyInputBindings(settings, host.Input(), &warnings);
        for (const std::string& warning : warnings) Log::Warning("Input: {}", warning);
        Log::Info("Input: {} action(s)", actions);

        // The project's rendering settings, then --depth-prepass and --shadows if given
        IRenderer* renderer = host.Renderer();
        ProjectSettings::ApplyRendering(settings.Get<ProjectRenderingSettings>(), renderer);
        if (options.depthPrepass != SwitchOption::Project)
            renderer->SetDepthPrepass(options.depthPrepass == SwitchOption::On);
        if (options.shadows != SwitchOption::Project) {
            ShadowSettings shadows = renderer->GetShadowSettings();
            shadows.enabled        = options.shadows == SwitchOption::On;
            renderer->SetShadowSettings(shadows);
        }
        Log::Info("Depth prepass: {}", renderer->IsDepthPrepassEnabled() ? "on" : "off");
        const ShadowSettings shadows = renderer->GetShadowSettings();
        if (shadows.enabled)
            Log::Info("Shadows: {} cascade(s) of {}, up to {:.0f} m", shadows.cascadeCount, shadows.resolution,
                      shadows.maxDistance);
        else
            Log::Info("Shadows: off");

        // The view the scene is drawn into; shown in the window by PresentView
        view = renderer->CreateView(host.Width(), host.Height());
        if (view == INVALID_VIEW) {
            Log::Error("Could not create the game view");
            return false;
        }
        if (options.viewMode != ViewMode::Lit) Log::Info("View mode: {}", ViewModeLabel(options.viewMode));
        return true;
    }

    bool LoadGame() {
        const std::string path = (ExecutableDirectory() / "game.dll").string();

        gameModule = std::make_unique<ScopedModule<IGameModule>>();
        if (!gameModule->Load(path.c_str(), "CreateGame", "DestroyGame")) {
            Log::Error("game.dll could not be loaded: {}", path);
            return false;
        }

        const GameContext ctx = host.MakeGameContext();
        if (const char* missing = ctx.FirstMissing()) {
            Log::Error("GameContext: '{}' is not set - game.dll not started", missing);
            return false;
        }

        game = gameModule->Create();
        if (!game || !game->Init(ctx)) {
            Log::Error("game.dll did not start (Init failed)");
            // Not initialised, so not shut down: only its components (it may
            // have registered some before failing) and the instance go
            host.components.UnregisterAllOwnedBy(ComponentOwner::Game);
            gameModule->Destroy(game);
            game = nullptr;
            return false;
        }
        return true;
    }

    bool OpenScene() {
        std::filesystem::path scene;
        if (!options.scene.empty()) {
            scene = options.scene;
            if (scene.is_relative()) scene = contentRoot / scene;
        } else {
            scene = ProjectSettings::StartupScenePath(settings, contentRoot.string());
            if (scene.empty()) {
                Log::Error("The project has no startup scene (Project Settings > General)");
                return false;
            }
        }

        SceneSerializer::LegacyMaterials legacy;
        const SceneResult opened = SceneSerializer::LoadFromFile(scene.string().c_str(), host.Scene(), &legacy);
        if (!opened.ok) {
            Log::Error("Scene not loaded: {}", opened.message);
            return false;
        }
        // F8: only the editor turns an old materials table into assets
        if (!legacy.Empty()) {
            Log::Error("{} is an old scene (materials table, before v3) - open and save it in the editor first",
                       scene.string());
            return false;
        }

        // game.dll registered its components before this load (F7); anything
        // still unresolved is a component the game no longer has
        SceneSerializer::ResolveUnresolvedComponents(host.Scene());
        SceneAssets::EnsureLoaded(host.Scene(), &host.materials, &host.meshes, &host.textures);
        Log::Info("Scene: {}", scene.string());
        return true;
    }

    bool Start() {
        if (!LoadProject()) return false;
        if (!StartEngine()) return false;
        if (!LoadGame()) return false;
        if (!OpenScene()) return false;

        const ProjectPhysicsSettings& physics = settings.Get<ProjectPhysicsSettings>();
        session.SetPhysicsSettings(physics.gravity, physics.stepRate);
        session.SetCollisionMatrix(ProjectSettings::CollisionMatrixFrom(settings.Get<ProjectCollisionSettings>()));
        session.SetInput(host.Input()); // follow cameras' Look (Phase 29)
        session.SetAnimation(&host.animation);
        session.SetEventBus(&host.eventBus); // collision events
        const uint32_t bodies = session.Begin(host.Scene(), host.Physics());
        Log::Info("Playing ({} physics bodies)", bodies);

        statsSwitch.SetVisible(options.stats);
        if (options.plugins) LoadPlugins(); // last: a plugin only ever sees a running game
        return true;
    }

    // A plugin that doesn't load is logged; the game starts anyway
    void LoadPlugins() {
        const std::filesystem::path folder = ExecutableDirectory() / "game_plugins";
        std::error_code             error;
        if (!std::filesystem::is_directory(folder, error)) {
            Log::Warning("--plugins: there is no folder {}", folder.string());
            return;
        }
        GamePluginContext context;
        context.stats = &statsSwitch;
        plugins.Load(folder.string(), context);
    }

    // ── Frame loop ─────────────────────────────────────────────────────────

    void Run() {
        IPlatform* platform = host.Platform();
        IRenderer* renderer = host.Renderer();
        IScene*    scene    = host.Scene();
        const HWND hwnd     = static_cast<HWND>(platform->GetWindowHandle());

        uint32_t width  = host.Width();
        uint32_t height = host.Height();

        LARGE_INTEGER frequency, previous;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&previous);

        long long frame = 0;
        while (!platform->ShouldClose()) {
            if (options.frames > 0 && frame >= options.frames) break;

            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            float dt = static_cast<float>(now.QuadPart - previous.QuadPart) / static_cast<float>(frequency.QuadPart);
            const float frameMs = dt * 1000.f; // the real frame time, for the stats overlay
            if (dt > 0.1f) dt = 0.1f;
            previous = now;

            platform->PollEvents();
            cursor.Update(hwnd, settings.Get<ProjectWindowSettings>().lockCursor);
            host.UpdateInput(); // this frame's input snapshot, before the game reads it

            // F3: the stats overlay. Read from the keyboard, not an input
            // action: a debug toggle needs no project binding. Only while the
            // window has focus; nothing is saved.
            statsSwitch.UpdateKey(GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_F3) & 0x8000) != 0);

            // Before the check for a minimized window: that skips the rest of
            // the frame, and plugins keep running
            plugins.Update();

            // Window resized (or made full screen): swapchain and view follow.
            // Minimized (0 x 0): nothing to draw.
            uint32_t newWidth = width, newHeight = height;
            if (ClientSize(hwnd, &newWidth, &newHeight) && (newWidth == 0 || newHeight == 0)) {
                Sleep(16);
                continue;
            }
            if (newWidth != width || newHeight != height) {
                width  = newWidth;
                height = newHeight;
                renderer->Resize(width, height);
                renderer->ResizeView(view, width, height);
            }

            host.Audio()->Update();
            host.FlushAssets(); // before BeginFrame

            renderer->BeginFrame();
            renderer->Clear(0.f, 0.f, 0.f);

            // Physics steps, game.dll's Update, animation and the follow cameras
            session.Tick(dt, game);

            renderer->BeginView(view);
            if (ApplyCamera(renderer, scene, width, height)) {
                renderer->SetViewMode(options.viewMode); // per view: BeginView reset it to Lit
                RenderSystem::Draw(scene, &host.meshes, &host.materials, &host.textures, renderer,
                                   &host.animation.Poses(), &host.environments);
                if (IDebugDraw* debugDraw = host.DebugDraw()) debugDraw->Render(dt);
            }
            // Without a plugin and with the overlay off, nobody reads the numbers
            if (plugins.Count() > 0 || statsSwitch.IsVisible()) {
                const FrameStats measured = MeasureFrame(renderer, scene, frameMs);
                statsSwitch.SetLastFrame(measured);
                if (statsSwitch.IsVisible()) DrawStats(renderer, measured);
            }
            renderer->EndView();

            renderer->PresentView(view);
            renderer->EndFrame();
            ++frame;
        }
        cursor.Release(); // the cursor is back before the window goes
        Log::Info("Stopped after {} frame(s)", frame);
    }

    // ── Stats overlay (--stats, F3) ────────────────────────────────────────
    // This frame's numbers, for the overlay and for plugins. GPU time, draw
    // calls and culling are the renderer's last finished frame.
    FrameStats MeasureFrame(IRenderer* renderer, IScene* scene, const float frameMs) {
        FrameStats f;
        f.cpuMs        = frameMs;
        f.gpuMs        = renderer->GetLastGPUFrameTimeMs();
        f.physicsMs    = session.LastPhysicsMs();
        f.physicsSteps = session.LastPhysicsSteps();
        f.drawCalls    = renderer->GetDrawCallCount();
        renderer->GetCullingStats(&f.culling);
        f.entities = scene->GetAllEntities(nullptr, 0);
        f.bodies   = session.BodyCount();
        return f;
    }

    // The numbers into the overlay, its lines top left
    void DrawStats(IRenderer* renderer, const FrameStats& measured) {
        stats.Push(measured);

        const float lineHeight = renderer->GetDebugTextLineHeight();
        if (lineHeight <= 0.f) return; // no debug font: logged once by the renderer
        constexpr float kMargin = 10.f;
        for (uint32_t i = 0; i < StatsOverlay::kLineCount; ++i)
            renderer->DrawScreenText(kMargin, kMargin + lineHeight * static_cast<float>(i), stats.Line(i),
                                     {1.f, 1.f, 0.6f});
    }

    // The scene's primary camera; false (and one warning) if there is none
    bool ApplyCamera(IRenderer* renderer, IScene* scene, const uint32_t width, const uint32_t height) {
        const EntityID camera = scene->GetPrimaryCamera();
        CameraDesc     desc;
        if (camera == INVALID_ENTITY || !scene->GetCamera(camera, &desc)) {
            if (!warnedNoCamera) Log::Warning("The scene has no primary camera - nothing is drawn");
            warnedNoCamera = true;
            return false;
        }

        mat4 world;
        scene->GetWorldTransform(camera, &world);
        const float aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.f;
        renderer->SetCamera(CameraMath::ViewFromWorld(world), CameraMath::Projection(desc, aspect));
        return true;
    }

    // ── Shutdown ───────────────────────────────────────────────────────────

    void Shutdown() {
        plugins.Shutdown(); // first, while everything they can call still works
        session.End();

        // game.dll: shut down, its components removed while their infos are
        // still valid, then the DLL freed — before any engine module goes
        if (game) {
            game->Shutdown();
            host.components.UnregisterAllOwnedBy(ComponentOwner::Game);
            gameModule->Destroy(game);
            game = nullptr;
        }
        gameModule.reset();

        host.Shutdown();
    }
};

} // namespace

int main(const int argc, char** argv) {
    LogCapture logCapture; // before the runtime, so it outlives it
    Runtime    runtime;
    if (!ParseOptions(argc, argv, runtime.options)) return 1;

    // The game has no Console panel, so nobody takes the lines out
    if (runtime.options.logFile && !logCapture.Start({.file = LogCapture::DefaultFile(), .keepLines = false}))
        Log::Warning("--log-file: the output can't be captured, so there is no log file");

    const bool started = runtime.Start();
    if (started) runtime.Run();
    runtime.Shutdown();
    return started ? 0 : 1;
}