#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h> // DragAcceptFiles / DragQueryFile — Explorer drops
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>

#include "crash_handler.hpp"
#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "i_scripting.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_debug_draw.hpp"
#include "log_capture.hpp"
#include "editor_ui.hpp"
#include "module_loader.hpp"
#include "game_context.hpp"
#include "event_bus.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"
#include "component_registry.hpp"
#include "asset_reloader.hpp"
#include "scene_serializer.hpp"
#include "scene_assets.hpp"
#include "render_system.hpp"
#include "play_controller.hpp"
#include "scene_document.hpp"
#include "math.hpp"
#include "log.hpp"

using Microsoft::WRL::ComPtr;

// ── ImGui Win32 message hook ───────────────────────────────────────────────
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

static HWND g_hwnd = nullptr;
static WNDPROC g_original_wndproc = nullptr;

// Set by the window's close button (WM_CLOSE). The editor doesn't close right
// away: EditorUI::RequestExit asks about unsaved changes first.
static bool g_closeRequested = false;

// Files dropped from Explorer (WM_DROPFILES), and where — client coordinates.
// Collected in the window procedure, handed to the UI in the main loop
// (Phase 18, Step 5).
static std::vector<std::string> g_droppedFiles;
static POINT                    g_dropPoint = {};

static LRESULT CALLBACK EditorWndProc(const HWND hwnd, const UINT msg, const WPARAM wp, const LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    if (msg == WM_CLOSE) {
        g_closeRequested = true; // handled in the main loop — not forwarded
        return 0;
    }
    if (msg == WM_DROPFILES) {
        const auto drop  = reinterpret_cast<HDROP>(wp);
        const UINT count = DragQueryFileA(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT  length = DragQueryFileA(drop, i, nullptr, 0);
            std::string path(length, '\0');
            DragQueryFileA(drop, i, path.data(), length + 1); // writes the terminator into the spare byte
            g_droppedFiles.push_back(std::move(path));
        }
        DragQueryPoint(drop, &g_dropPoint);
        DragFinish(drop);
        return 0;
    }
    return CallWindowProcW(g_original_wndproc, hwnd, msg, wp, lp);
}

// The folder editor.exe is in, with a trailing slash. Paths the editor owns
// are resolved against this — never against the working directory, which a
// Windows file dialog can change behind our back (File > Open did, and the
// watcher then cooked into game/assets/scenes/assets/...).
static std::string ExecutableDirectory() {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    const std::string file  = path;
    const size_t      slash = file.find_last_of("\\/");
    return slash == std::string::npos ? std::string() : file.substr(0, slash + 1);
}

// ── EditorApp ─────────────────────────────────────────────────────────────

struct EditorApp {
    // ── Modules ───────────────────────────────────────────────────────────
    ScopedModule<IPlatform>  platformMod;
    ScopedModule<IRenderer>  rendererMod;
    // Absolute cooked-asset folder: <editor.exe folder>/assets
    std::string cookedDir = ExecutableDirectory() + NOX_ASSET_OUTPUT_DIR;

    ScopedModule<IScene>     sceneMod;
    ScopedModule<IScripting> scriptingMod;
    ScopedModule<IPhysics>   physicsMod;
    ScopedModule<IAudio>     audioMod;
    ScopedModule<IDebugDraw> debugDrawMod;

    // ── Module instances ──────────────────────────────────────────────────
    IPlatform*  platform  = nullptr;
    IRenderer*  renderer  = nullptr;
    IScene*     scene     = nullptr;
    IScripting* scripting = nullptr;
    IPhysics*   physics   = nullptr;
    IAudio*     audio     = nullptr;
    IDebugDraw* debugDraw = nullptr;

    // ── D3D12 / ImGui resources ───────────────────────────────────────────
    ComPtr<ID3D12Device>              device;
    ComPtr<ID3D12DescriptorHeap>      srv_heap;
    ComPtr<ID3D12CommandAllocator>    imgui_allocators[2];
    ComPtr<ID3D12GraphicsCommandList> imgui_cmd_list;

    D3D12_CPU_DESCRIPTOR_HANDLE offscreen_cpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE offscreen_gpu = {};

    // ── Engine systems ────────────────────────────────────────────────────
    EventBus         eventBus;
    MeshRegistry     meshRegistry;
    TextureRegistry  textureRegistry;
    MaterialRegistry materialRegistry; // material assets (Phase 19), keyed by AssetID
    // Every component type: the engine's, plus game.dll's while it is loaded
    // (Phase 17). Outlives scripting — see Shutdown.
    ComponentRegistry componentRegistry;
    AssetReloader    assetReloader; // registry hot reload, independent of game.dll
    PlayController   playController; // Edit / Play / Paused
    SceneDocument    sceneDocument;  // current scene file + unsaved changes
    EditorUI         ui;
    LogCapture*      logCapture = nullptr; // owned by main(), outlives the app

    // ── Window state ──────────────────────────────────────────────────────
    uint32_t win_width  = 1280;
    uint32_t win_height = 720;

    // ─────────────────────────────────────────────────────────────────────

    bool LoadModules() {
        if (!platformMod.Load("engine.platform.dll",   "CreatePlatform",  "DestroyPlatform"))  return false;
        if (!rendererMod.Load("engine.renderer.dll",   "CreateRenderer",  "DestroyRenderer"))  return false;
        if (!sceneMod.Load("engine.scene.dll",         "CreateScene",     "DestroyScene"))     return false;
        if (!scriptingMod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting")) return false;
        if (!physicsMod.Load("engine.physics.dll",     "CreatePhysics",   "DestroyPhysics"))   return false;
        if (!audioMod.Load("engine.audio.dll",         "CreateAudio",     "DestroyAudio"))     return false;

        // Optional module: the editor and game run without it, just with no debug
        // drawing. Every use below is null-checked, and game code already checks
        // GameContext::debugDraw before using it.
        if (!debugDrawMod.Load("engine.debugdraw.dll", "CreateDebugDraw", "DestroyDebugDraw"))
            printf("Warning: engine.debugdraw.dll not loaded — debug drawing disabled\n");
        return true;
    }

    bool InitGraphics() {
        // ── Platform / window ──────────────────────────────────────────────
        platform = platformMod.Create();
        if (!platform->OpenWindow("Nox Editor", win_width, win_height)) {
            printf("Failed to open window\n");
            return false;
        }

        g_hwnd = static_cast<HWND>(platform->GetWindowHandle());

        // The editor starts maximized (the game keeps the platform's normal
        // window). Read the new client size so the renderer is created at the
        // maximized size instead of resizing on the first frame.
        ShowWindow(g_hwnd, SW_MAXIMIZE);
        if (RECT client_rect; GetClientRect(g_hwnd, &client_rect)) {
            win_width  = static_cast<uint32_t>(client_rect.right - client_rect.left);
            win_height = static_cast<uint32_t>(client_rect.bottom - client_rect.top);
        }

        // ── Renderer ──────────────────────────────────────────────────────
        renderer = rendererMod.Create();
        if (!renderer->Init(g_hwnd, win_width, win_height)) {
            printf("Failed to init renderer\n");
            return false;
        }

        // ── Scene ─────────────────────────────────────────────────────────
        scene = sceneMod.Create();
        scene->Init();
        // The serializer reads and writes generic components through it (Phase 17)
        scene->SetComponentRegistry(&componentRegistry);
        // The engine's components (declared in engine.scene) — before any
        // scene is opened and before game.dll registers its own, so they come
        // first in the registry's order
        scene->RegisterComponents(componentRegistry);

        // ── Physics ───────────────────────────────────────────────────────
        physics = physicsMod.Create();
        if (!physics->Init({0.f, -9.8f, 0.f})) {
            printf("Failed to init physics\n");
            return false;
        }

        // ── Audio ─────────────────────────────────────────────────────────
        audio = audioMod.Create();
        if (!audio->Init(1.0f)) {
            printf("Failed to init audio\n");
            return false;
        }

        // ── Debug draw ────────────────────────────────────────────────────
        // Needs renderer and physics; created before scripting so game.dll
        // receives it through GameContext.
        // Optional — stays nullptr if the DLL is missing or Init fails.
        if (debugDrawMod.Valid()) {
            debugDraw = debugDrawMod.Create();
            if (debugDraw && !debugDraw->Init(renderer, physics)) {
                printf("Warning: debug draw failed to init — debug drawing disabled\n");
                debugDrawMod.Destroy(debugDraw);
                debugDraw = nullptr;
            }
        }

        // ── Scripting ─────────────────────────────────────────────────────
        // game.dll itself is loaded at the end of InitGraphics, after EditorUI
        // has cooked the source assets (see "Game" below).
        scripting = scriptingMod.Create();
        scripting->Init();

        // ── D3D12 device ──────────────────────────────────────────────────
        device.Attach(static_cast<ID3D12Device*>(renderer->GetDevice()));
        device->AddRef();

        // ── Shared SRV heap ───────────────────────────────────────────────
        {
            D3D12_DESCRIPTOR_HEAP_DESC desc = {};
            desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors = 3; // 0: ImGui font, 1: Scene view, 2: Game view
            desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&srv_heap));
        }

        const uint32_t srv_descriptor_size = device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        const D3D12_CPU_DESCRIPTOR_HANDLE font_cpu = srv_heap->GetCPUDescriptorHandleForHeapStart();
        const D3D12_GPU_DESCRIPTOR_HANDLE font_gpu = srv_heap->GetGPUDescriptorHandleForHeapStart();
        offscreen_cpu = {font_cpu.ptr + srv_descriptor_size};
        offscreen_gpu = {font_gpu.ptr + srv_descriptor_size};

        renderer->CopyOffscreenSRVTo(&offscreen_cpu);

        // Game view: its own renderer view, shown through slot 2. Sized by the
        // panel on the first frames (GameViewPanel::ResizeView).
        const ViewHandle game_view = renderer->CreateView(win_width, win_height);
        if (game_view == INVALID_VIEW) printf("Warning: Game view unavailable (CreateView failed)\n");
        const D3D12_CPU_DESCRIPTOR_HANDLE game_view_cpu = {font_cpu.ptr + 2 * srv_descriptor_size};
        const D3D12_GPU_DESCRIPTOR_HANDLE game_view_gpu = {font_gpu.ptr + 2 * srv_descriptor_size};

        // ── ImGui command allocators and list ─────────────────────────────
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[0]));
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[1]));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, imgui_allocators[0].Get(), nullptr,
                                  IID_PPV_ARGS(&imgui_cmd_list));
        imgui_cmd_list->Close();

        // ── Subclass window for ImGui ─────────────────────────────────────
        g_original_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditorWndProc)));
        DragAcceptFiles(g_hwnd, TRUE); // Explorer drops arrive as WM_DROPFILES

        // ── EditorUI ──────────────────────────────────────────────────────
        if (!ui.Init(g_hwnd, device.Get(), 2, DXGI_FORMAT_R8G8B8A8_UNORM, srv_heap.Get(), font_cpu, font_gpu,
                     &eventBus, NOX_ASSET_SOURCE_DIR, cookedDir.c_str())) {
            printf("Failed to init EditorUI\n");
            return false;
        }

        ui.SetScene(scene);
        ui.SetMaterialRegistry(&materialRegistry);
        ui.SetMeshRegistry(&meshRegistry);
        ui.SetRenderer(renderer);
        ui.SetPlatform(platform);
        ui.SetOffscreenHandles(offscreen_cpu, offscreen_gpu);
        ui.gameView.SetView(game_view, game_view_cpu, game_view_gpu);
        ui.SetScripting(scripting);
        ui.SetDebugDraw(debugDraw);
        ui.SetLogCapture(logCapture);

        // ── Scene ─────────────────────────────────────────────────────────
        // After ui.Init: AssetWatcher::Init cooks every stale or missing source
        // asset synchronously, so the scene's assets exist on disk by now.
        // The asset registries resolve AssetIDs to "<cooked dir>/<uuid>.<ext>"
        meshRegistry.Init(cookedDir.c_str());
        textureRegistry.Init(cookedDir.c_str());
        materialRegistry.Init(cookedDir.c_str());
        assetReloader.Init(&eventBus, &meshRegistry, &textureRegistry, &materialRegistry);
        // A material with unsaved edits is kept as it is when its file changes
        assetReloader.SetMaterialHold([this](const AssetID& id) { return ui.materialEditor.IsDirty(id); });

        // The scene belongs to the editor (Phase 14, Decision 7): loaded from a
        // file, drawn by RenderSystem, independent of game.dll
        // Opening also requests every referenced mesh and texture; they load at
        // the first FlushPending of the frame loop, outside the render pass
        sceneDocument.Init(scene, &materialRegistry, &meshRegistry, &textureRegistry);
        // The scene from the last session if it still exists, else the
        // default scene (Phase 21, Step 3; the project's startup scene in Step 5)
        const std::string startup = ui.StartupScene(NOX_DEFAULT_SCENE);
        const SceneResult opened  = startup.empty() ? SceneResult{} : sceneDocument.Open(startup.c_str());
        if (opened.ok) {
            ui.ReportMissingAssets(sceneDocument.DisplayName()); // toast only if something is missing
        } else {
            Log::Warning("Scene: starting with an empty scene");
            ui.notifications.Push(ToastType::Warning, "Startup scene not loaded",
                                  startup.empty() ? std::string("no scene file found - starting with an empty scene")
                                                  : std::string(opened.message) + " - starting with an empty scene");
            sceneDocument.New();
        }

        // Play mode: snapshot + PhysicsSync on Play, restore on Stop
        playController.Init(scene, physics, &materialRegistry, &meshRegistry, &textureRegistry);
        ui.SetPlayController(&playController);
        ui.SetSceneDocument(&sceneDocument, NOX_SCENE_DIR);
        // An old (v1 / v2) default scene: turn its materials table into assets
        // now that the editor has the asset pipeline and the document
        ui.MigrateLegacyMaterials();

        // ── Game ──────────────────────────────────────────────────────────
        // game.dll only adds behaviour now — it no longer creates the scene

        GameContext ctx;
        ctx.scene            = scene;
        ctx.physics          = physics;
        ctx.audio            = audio;
        ctx.renderer         = renderer;
        ctx.eventBus         = &eventBus;
        ctx.meshRegistry     = &meshRegistry;
        ctx.textureRegistry  = &textureRegistry;
        ctx.materialRegistry = &materialRegistry;
        ctx.debugDraw        = debugDraw;
        ctx.components       = &componentRegistry;

        if (scripting->LoadGame("game.dll", ctx)) {
            // The default scene was opened before game.dll registered its
            // components, so they were loaded as unresolved JSON
            if (const uint32_t resolved = SceneSerializer::ResolveUnresolvedComponents(scene); resolved > 0)
                Log::Info("Scene: resolved {} game component(s)", resolved);
            ui.notifications.Push(ToastType::Success, "Game module loaded", "game.dll");
        } else {
            printf("Warning: game.dll not loaded — hot reload unavailable\n");
            ui.notifications.Push(ToastType::Error, "Game module not loaded",
                                  "game.dll could not be loaded - game code and hot reload are unavailable");
        }

        return true;
    }

    void RunLoop() {
        printf("Editor running...\n");

        uint32_t prev_width  = win_width;
        uint32_t prev_height = win_height;

        LARGE_INTEGER perf_freq, perf_prev;
        QueryPerformanceFrequency(&perf_freq);
        QueryPerformanceCounter(&perf_prev);

        while (!ui.ExitApproved() && !platform->ShouldClose()) {
            // ── Delta time ─────────────────────────────────────────────────
            LARGE_INTEGER perf_now;
            QueryPerformanceCounter(&perf_now);
            float dt = static_cast<float>(perf_now.QuadPart - perf_prev.QuadPart) /
                       static_cast<float>(perf_freq.QuadPart);
            dt = dt > 0.1f ? 0.1f : dt;
            perf_prev = perf_now;

            platform->PollEvents();

            // Window X / Alt+F4: ask about unsaved changes before leaving.
            // (Escape no longer quits — it cancels dialogs and popups now.)
            if (g_closeRequested) {
                g_closeRequested = false;
                ui.RequestExit();
            }

            // Files dropped from Explorer since the last frame: the Content
            // Browser imports them if they landed on it
            if (!g_droppedFiles.empty()) {
                ui.HandleDroppedFiles(g_droppedFiles, static_cast<float>(g_dropPoint.x),
                                      static_cast<float>(g_dropPoint.y));
                g_droppedFiles.clear();
            }

            // ── Hot reload check ───────────────────────────────────────────
            scripting->Tick();

            // ── Feed frame time to performance panel ───────────────────────
            ui.performance.PushFrameTime(dt, renderer->GetLastGPUFrameTimeMs());

            // ── Update audio ───────────────────────────────────────────────
            audio->Update();

            // ── Window resize ──────────────────────────────────────────────
            RECT client_rect;
            GetClientRect(g_hwnd, &client_rect);
            win_width  = static_cast<uint32_t>(client_rect.right  - client_rect.left);
            win_height = static_cast<uint32_t>(client_rect.bottom - client_rect.top);

            if (win_width != prev_width || win_height != prev_height) {
                renderer->Resize(win_width, win_height);
                prev_width  = win_width;
                prev_height = win_height;
            }

            // ── Offscreen resize ───────────────────────────────────────────
            if (const ImVec2 vp_size = ui.GetSceneViewSize(); vp_size.x >= 1.f && vp_size.y >= 1.f) {
                if (renderer->ResizeOffscreen(static_cast<uint32_t>(vp_size.x), static_cast<uint32_t>(vp_size.y))) {
                    renderer->CopyOffscreenSRVTo(&offscreen_cpu);
                }
            }

            // Game view: resize to its panel, re-copy its SRV if recreated
            ui.gameView.ResizeView();

            // ── Move the editor camera (matrices are set per view below) ──
            ui.Update(dt);

            // ── Flush pending mesh reloads ─────────────────────────────────
            // Must happen before BeginOffscreen — destroying old mesh handles
            // while command recording is in progress causes DEVICE_HUNG.
            meshRegistry.FlushPending(renderer);
            materialRegistry.FlushPending(&textureRegistry); // before textures: it requests the ones it uses
            textureRegistry.FlushPending(renderer);

            // ── Render ─────────────────────────────────────────────────────
            renderer->BeginFrame();
            renderer->Clear(0.1f, 0.1f, 0.15f);

            // Physics and game.dll run only in Play mode (or one Step while
            // paused); before any view, so every view shows where physics left
            // the scene. (No renderer calls in here: game.dll only queues debug shapes.)
            playController.Update(dt, scripting->GetGame());

            // ── Scene view: editor camera + editor overlays ───────────────
            // Always rendered (even as a hidden tab), so the debug labels
            // snapshot and the editor overlays are there every frame
            renderer->BeginView(DEFAULT_VIEW);
            ui.sceneView.ApplyCamera();

            // The scene draws itself in every mode — with or without a game
            RenderSystem::Draw(scene, &meshRegistry, &materialRegistry, &textureRegistry, renderer);

            // Editor overlays (selection outline, ...): after the scene, so
            // hidden parts can be dimmed; before debug lines, so they stay on top
            ui.sceneView.DrawSceneOverlays();

            // Debug-draw demo, only in a scene with a Debug Showcase entity
            // (Edit and Play mode). Queues shapes for the Render below
            ui.debugShowcase.Update(scene, debugDraw, dt);

            // Physics overlay + any shapes queued this frame (e.g. by game.dll).
            // Settings are driven by the editor's Debug menu. Draw only — the
            // shapes are aged once, after the last view (Advance below)
            if (debugDraw) debugDraw->Draw();

            renderer->EndView();

            // ── Game view: the scene's primary camera, no editor overlays ─
            // (debug rendering only if its toolbar's "Debug" toggle is on)
            // Skipped while the panel is closed or a hidden tab, or with no camera
            if (ui.gameView.WantsRender()) {
                renderer->BeginView(ui.gameView.GetView());
                if (ui.gameView.ApplyCamera()) {
                    RenderSystem::Draw(scene, &meshRegistry, &materialRegistry, &textureRegistry, renderer);

                    // Optional debug rendering ("Debug" in the Game view's toolbar):
                    // the same queue as the Scene view, seen through the game camera
                    if (debugDraw && ui.gameView.WantsDebugDraw()) debugDraw->Draw();
                }
                renderer->EndView();
            }

            // Age timed shapes and drop one-frame ones, once, after every view drew them
            if (debugDraw) debugDraw->Advance(dt);

            // ── ImGui ──────────────────────────────────────────────────────
            const uint32_t frame_index = renderer->GetFrameIndex();
            imgui_allocators[frame_index]->Reset();
            imgui_cmd_list->Reset(imgui_allocators[frame_index].Get(), nullptr);

            D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
            renderer->GetCurrentRTV(&rtv);
            imgui_cmd_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

            D3D12_VIEWPORT vp      = {0.f, 0.f, (float)win_width, (float)win_height, 0.f, 1.f};
            D3D12_RECT     scissor = {0, 0, (LONG)win_width, (LONG)win_height};
            imgui_cmd_list->RSSetViewports(1, &vp);
            imgui_cmd_list->RSSetScissorRects(1, &scissor);

            ID3D12DescriptorHeap* heaps[] = {srv_heap.Get()};
            imgui_cmd_list->SetDescriptorHeaps(1, heaps);

            ui.BeginFrame();
            EditorUI::EndFrame(imgui_cmd_list.Get());

            imgui_cmd_list->Close();
            renderer->SubmitCommandList(imgui_cmd_list.Get());
            renderer->EndFrame();
        }
    }

    void Shutdown() {
        // Closing while playing: destroy the bodies and put the authored scene
        // back, while physics and the registries are all still alive
        if (!playController.IsEditing()) playController.Stop();

        // Scripting shuts down first, while every module it may use is alive
        scripting->Shutdown();
        scriptingMod.Destroy(scripting);

        // Unloading game.dll must have removed its components. Anything left
        // points into freed memory, so only count them — reading the name
        // could crash.
        uint32_t leftover = 0;
        for (uint32_t i = 0; i < componentRegistry.Count(); ++i) {
            if (componentRegistry.OwnerAt(i) == ComponentOwner::Game) ++leftover;
        }
        if (leftover > 0) Log::Error("{} game component(s) still registered after game.dll unloaded", leftover);
        componentRegistry.Clear();

        // The scene's assets belong to the editor now: release them while the
        // renderer is still alive
        assetReloader.Shutdown();
        meshRegistry.Shutdown(renderer);
        textureRegistry.Shutdown(renderer);
        materialRegistry.Shutdown();

        // Debug draw holds renderer/physics pointers — release it before either
        // goes away, and after game.dll can no longer queue shapes into it.
        if (debugDraw) {
            debugDraw->Shutdown();
            debugDrawMod.Destroy(debugDraw);
            debugDraw = nullptr;
        }

        // Stop the asset watcher before draining the GPU
        ui.Shutdown();

        // Flush the GPU before releasing any resources
        renderer->Shutdown();

        audio->Shutdown();
        audioMod.Destroy(audio);

        physics->Shutdown();
        physicsMod.Destroy(physics);

        scene->Shutdown();
        sceneMod.Destroy(scene);

        rendererMod.Destroy(renderer);

        platform->Shutdown();
        platformMod.Destroy(platform);
    }
};

// ── Entry point ───────────────────────────────────────────────────────────

int main() {
    // Install before any DLL loads so crashes in module constructors and
    // hot-reloaded game code are also caught and dumped.
    InstallCrashHandler();

    // Tee stdout/stderr into the Console panel. Started before any module loads
    // so startup logs are captured; declared before the app so it outlives it.
    LogCapture logCapture;
    if (!logCapture.Start()) printf("Warning: log capture unavailable — Console panel will stay empty\n");

    EditorApp app;
    app.logCapture = &logCapture;

    if (!app.LoadModules())  return 1;
    if (!app.InitGraphics()) return 1;

    app.RunLoop();
    app.Shutdown();

    // Restore the plain console; anything printed after this is not captured
    logCapture.Stop();

    return 0;
}