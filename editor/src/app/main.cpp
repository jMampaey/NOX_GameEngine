#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h> // DragAcceptFiles / DragQueryFile — Explorer drops
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include <memory>
#include <filesystem>

#include "crash_handler.hpp"
#include "engine_host.hpp"
#include "log_capture.hpp"
#include "editor_ui.hpp"
#include "input_bindings_editor.hpp"
#include "collision_matrix_editor.hpp"
#include "game_context.hpp"
#include "asset_reloader.hpp"
#include "scene_serializer.hpp"
#include "scene_assets.hpp"
#include "render_system.hpp"
#include "play_controller.hpp"
#include "project_settings.hpp"
#include "rendering_settings_sync.hpp"
#include "scene_document.hpp"
#include "math.hpp"
#include "skeleton_debug.hpp"
#include "log.hpp"
#include "editor_paths.hpp"
#include "editor_play_controls.hpp"
#include "editor_plugins.hpp"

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
    // ── Engine modules and systems (Phase 22: shared with game.exe) ──────
    EngineHost host;

    // Absolute cooked-asset folder: <editor.exe folder>/assets
    std::string cookedDir = ExecutableDirectory() + NOX_ASSET_OUTPUT_DIR;

    // Shorthands for host.X(), set once Start succeeded
    IPlatform*  platform  = nullptr;
    IRenderer*  renderer  = nullptr;
    IScene*     scene     = nullptr;
    IScripting* scripting = nullptr;
    IAudio*     audio     = nullptr;
    IDebugDraw* debugDraw = nullptr;
    IInput*     input     = nullptr;

    // ── D3D12 / ImGui resources ───────────────────────────────────────────
    ComPtr<ID3D12Device>              device;
    ComPtr<ID3D12DescriptorHeap>      srv_heap;
    ComPtr<ID3D12CommandAllocator>    imgui_allocators[2];
    ComPtr<ID3D12GraphicsCommandList> imgui_cmd_list;

    D3D12_CPU_DESCRIPTOR_HANDLE offscreen_cpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE offscreen_gpu = {};

    // ── Editor systems ────────────────────────────────────────────────────
    AssetReloader  assetReloader;  // registry hot reload, independent of game.dll
    PlayController playController; // Edit / Play / Paused
    SceneDocument  sceneDocument;  // current scene file + unsaved changes
    EditorUI       ui;
    InputBindingsEditor bindingsEditor; // Project Settings > Project/Input (Phase 28)
    RenderingSettingsSync renderingSync; // Project Settings > Project/Rendering into the renderer (depth prepass)
    LogCapture*    logCapture = nullptr; // owned by main(), outlives the app
    EditorPlayControls playControls{playController}; // what plugins see of Play mode
    EditorPlugins      plugins;                      // DLLs in <editor.exe folder>/plugins, if any

    // ── Window state ──────────────────────────────────────────────────────
    uint32_t win_width  = 1280;
    uint32_t win_height = 720;

    // Play mode last frame: the bindings are applied again when Play starts
    bool wasPlaying = false;

    // ─────────────────────────────────────────────────────────────────────

    // settings.Project.Input into engine.input (Phase 28). At startup, and
    // every time Play starts, so an edit in Project Settings applies on the
    // next Play without a rebuild. Skipped parts become one warning toast.
    void ApplyInputBindings() {
        std::vector<std::string> warnings;
        const uint32_t actions = ProjectSettings::ApplyInputBindings(ui.settings, input, &warnings);
        for (const std::string& warning : warnings) Log::Warning("Input: {}", warning);
        if (!warnings.empty())
            ui.notifications.Push(ToastType::Warning, "Input bindings",
                                  warnings.front() + (warnings.size() > 1 ? " (and more - see the Console)" : ""));
        Log::Info("Input: {} action(s)", actions);
    }

    bool Init() {
        // ── Engine modules ────────────────────────────────────────────────
        // The editor starts maximized (the game keeps the platform's normal
        // window); scripting is loaded for game.dll hot reload. game.dll
        // itself is loaded at the end of Init, after EditorUI has cooked the
        // source assets (see "Game" below).
        EngineHostDesc desc;
        desc.windowTitle   = "Nox Editor";
        desc.width         = win_width;
        desc.height        = win_height;
        desc.maximize      = true;
        desc.loadScripting = true;
        desc.loadDebugDraw = true;
        if (!host.Start(desc)) return false;

        platform   = host.Platform();
        renderer   = host.Renderer();
        scene      = host.Scene();
        scripting  = host.Scripting();
        audio      = host.Audio();
        debugDraw  = host.DebugDraw();
        input      = host.Input();
        win_width  = host.Width();
        win_height = host.Height();
        g_hwnd     = static_cast<HWND>(platform->GetWindowHandle());

        if (!scripting) {
            Log::Error("engine.scripting.dll did not start");
            return false;
        }

        // Game input only while playing (Phase 28): off in Edit mode
        input->SetEnabled(false);

        // ── D3D12 device ──────────────────────────────────────────────────
        device.Attach(static_cast<ID3D12Device*>(renderer->GetDevice()));
        device->AddRef();

        // ── Shared SRV heap ───────────────────────────────────────────────
        {
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
            heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heapDesc.NumDescriptors = 3; // 0: ImGui font, 1: Scene view, 2: Game view
            heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&srv_heap));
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
             &host.eventBus, EditorPaths::Current().assetSourceDir.c_str(), cookedDir.c_str())) {
            printf("Failed to init EditorUI\n");
            return false;
        }

        // Project Settings > Project/Input: the bindings editor instead of one
        // line of text. Press-to-bind reads keys from the platform and the pad
        // from engine.input.
        bindingsEditor.SetPlatform(platform);
        bindingsEditor.SetInput(input);
        ui.projectSettings.SetCustomDrawer("settings.Project.Input", [this](void* value) {
            auto* settings = static_cast<ProjectInputSettings*>(value);
            return bindingsEditor.Draw(settings->bindings, sizeof(settings->bindings));
        });
        // Project Settings > Project/Physics: the collision pairs as a grid
        ui.projectSettings.SetCustomDrawer("settings.Project.Collision", [](void* value) {
            return CollisionMatrixEditor::Draw(*static_cast<ProjectCollisionSettings*>(value));
        });

        ui.SetScene(scene);
        ui.SetMaterialRegistry(&host.materials);
        ui.SetMeshRegistry(&host.meshes);
        ui.SetEnvironmentRegistry(&host.environments);
        // The selection outline resolves materials with it: alpha-masked
        // pixels aren't outlined (PBR step 6)
        ui.sceneView.SetTextureRegistry(&host.textures);
        ui.SetRenderer(renderer);
        ui.SetPlatform(platform);
        ui.SetOffscreenHandles(offscreen_cpu, offscreen_gpu);
        ui.gameView.SetView(game_view, game_view_cpu, game_view_gpu);
        ui.gameView.SetPlatform(platform); // game input focus: Shift+F1 (Phase 28), Escape stops (Phase 29)
        ui.gameView.SetWindow(g_hwnd);
        ui.SetScripting(scripting);
        ui.SetDebugDraw(debugDraw);
        ui.SetLogCapture(logCapture);

        // ── Scene ─────────────────────────────────────────────────────────
        // After ui.Init: AssetWatcher::Init cooks every stale or missing source
        // asset synchronously, so the scene's assets exist on disk by now.
        // The asset registries resolve AssetIDs to "<cooked dir>/<uuid>.<ext>"
        host.InitAssetRegistries(cookedDir.c_str());
        assetReloader.Init(&host.eventBus, &host.meshes, &host.textures, &host.materials);
        // A material with unsaved edits is kept as it is when its file changes
        assetReloader.SetMaterialHold([this](const AssetID& id) { return ui.materialEditor.IsDirty(id); });
        // Re-imported skeletons and clips update a playing animation (Skeletal animation)
        assetReloader.SetAnimationRegistries(&host.skeletons, &host.clips);
        // Re-cooked environment maps update the lighting (HDR environment maps)
        assetReloader.SetEnvironmentRegistry(&host.environments);

        // The scene belongs to the editor (Phase 14, Decision 7): loaded from a
        // file, drawn by RenderSystem, independent of game.dll
        // Opening also requests every referenced mesh and texture; they load at
        // the first FlushAssets of the frame loop, outside the render pass
        sceneDocument.Init(scene, &host.materials, &host.meshes, &host.textures);
        // The scene from the last session if it still exists, else the
        // project's startup scene (Phase 21, Steps 3 and 5)
        const std::string startup = ui.StartupScene(ui.ProjectStartupScene());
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

        // Play mode: snapshot + PlaySession on Play, restore on Stop. The
        // follow cameras read Look from engine.input (Phase 29) — disabled
        // without Game view focus, so they then only follow.
        playController.Init(scene, host.Physics(), &host.materials, &host.meshes, &host.textures, input);
        playController.SetAnimation(&host.animation); // nox.Animator plays in Play mode
        playController.SetEventBus(&host.eventBus);   // collision events while playing
        ui.SetPlayController(&playController);
        ui.SetSceneDocument(&sceneDocument, EditorPaths::Current().sceneDir.c_str());
        // An old (v1 / v2) default scene: turn its materials table into assets
        // now that the editor has the asset pipeline and the document
        ui.MigrateLegacyMaterials();

        // ── Input bindings ────────────────────────────────────────────────
        // ui.Init loaded the project settings. Applied before game.dll starts,
        // so its Init already sees the project's actions.
        ApplyInputBindings();

        // ── Rendering settings ────────────────────────────────────────────
        // The depth prepass from the project, before the first frame; the
        // main loop re-applies it whenever the setting changes
        renderingSync.Tick(ui.settings.Get<ProjectRenderingSettings>(), renderer);

        // ── Game ──────────────────────────────────────────────────────────
        // game.dll only adds behaviour now — it no longer creates the scene
        const GameContext ctx = host.MakeGameContext();
        if (const char* missing = ctx.FirstMissing()) {
            // A host bug, not a user error: never hand game.dll a context with holes
            Log::Error("GameContext: '{}' is not set - game.dll not loaded", missing);
            ui.notifications.Push(ToastType::Error, "Game module not loaded",
                                  std::string("engine bug: GameContext.") + missing + " is not set");
        } else if (scripting->LoadGame("game.dll", ctx)) {
            // The default scene was opened before game.dll registered its
            // components, so they were loaded as unresolved JSON. Resolving
            // them is part of opening, not an edit: it must not leave the
            // freshly opened scene "unsaved".
            sceneDocument.ApplyLoadChange([&] {
                if (const uint32_t resolved = SceneSerializer::ResolveUnresolvedComponents(scene); resolved > 0)
                    Log::Info("Scene: resolved {} game component(s)", resolved);
            });
            ui.notifications.Push(ToastType::Success, "Game module loaded", "game.dll");
        } else {
            printf("Warning: game.dll not loaded — hot reload unavailable\n");
            ui.notifications.Push(ToastType::Error, "Game module not loaded",
                                  "game.dll could not be loaded - game code and hot reload are unavailable");
        }

        // ── Plugins ───────────────────────────────────────────────────────
        // Last, so a plugin only ever sees a complete editor. Play can't start
        // behind an open popup or dialog, or in the middle of a drag: the
        // toolbar can't be clicked then either.
        playControls.canStartPlaying = [] {
            return !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
                   !ImGui::IsAnyMouseDown();
        };
        for (const EditorPlugins::Problem& problem : plugins.Load(ExecutableDirectory() + "plugins", playControls))
            ui.notifications.Push(ToastType::Warning, "Plugin not loaded", problem.file + " - " + problem.message);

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

            // ── Plugins ────────────────────────────────────────────────────
            // Before anything reads the play mode, so a Play or Stop from a
            // plugin counts for this whole frame, like Escape below
            plugins.Update();

            // ── Game input (Phase 28) ──────────────────────────────────────
            // Only while playing (or paused) AND the Game view has input
            // focus (Play gives it, a click on the Game view gives it back,
            // Shift+F1 releases it). Play starting re-applies the project's
            // bindings, so edits made in Edit mode take effect. Updated every
            // frame, enabled or not, so input always knows what is held.
            // UpdateInputFocus may also Stop (Escape, Phase 29), so `playing`
            // is read after it.
            ui.gameView.UpdateInputFocus();
            const bool playing = !playController.IsEditing();
            if (playing && !wasPlaying) ApplyInputBindings();
            wasPlaying = playing;
            input->SetEnabled(playing && ui.gameView.HasInputFocus());
            host.UpdateInput();

            // Window X / Alt+F4: ask about unsaved changes before leaving.
            // (Escape no longer quits — it cancels dialogs and popups, and
            // stops Play mode.)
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

            // A press-to-bind whose page is no longer drawn stops listening
            bindingsEditor.Tick();

            // Project Settings > Rendering edited (or reverted): into the
            // renderer. Only on a change, so the Performance panel's
            // depth-prepass checkbox stays as set until then
            renderingSync.Tick(ui.settings.Get<ProjectRenderingSettings>(), renderer);

            // ── Move the editor camera (matrices are set per view below) ──
            ui.Update(dt);

            // ── Pending asset loads and hot reloads ────────────────────────
            // Must happen before BeginFrame — destroying old handles while
            // command recording is in progress causes DEVICE_HUNG.
            host.FlushAssets();

            // ── Render ─────────────────────────────────────────────────────
            renderer->BeginFrame();
            renderer->Clear(0.1f, 0.1f, 0.15f);

            // Physics and game.dll run only in Play mode (or one Step while
            // paused); before any view, so every view shows where physics left
            // the scene. (No renderer calls in here: game.dll only queues debug shapes.)
            playController.Update(dt, scripting->GetGame());

            // Edit mode: Animators show their clip's first frame (D6). While
            // playing, PlaySession runs the animation update itself
            if (!playController.IsSimulating()) host.animation.Preview(scene);

            // Debug-draw demo, only in a scene with a Debug Showcase entity
            // (Edit and Play mode). Queues shapes for the views below; runs
            // whether or not a view draws them, so timed shapes age the same
            ui.debugShowcase.Update(scene, debugDraw, dt);

            // ── Scene view: editor camera + editor overlays ───────────────
            // Skipped while the panel is closed or a hidden tab, like the Game
            // view: an unseen view would only cost GPU time (and count its
            // meshes twice in the Performance panel's culling line)
            if (ui.sceneView.IsVisible()) {
                renderer->BeginView(DEFAULT_VIEW);
                ui.sceneView.ApplyCamera();

                // The scene draws itself in every mode — with or without a game.
                // Animated entities are skinned with their current pose
                RenderSystem::Draw(scene, &host.meshes, &host.materials, &host.textures, renderer,
                                   &host.animation.Poses(), &host.environments);

                // Editor overlays (selection outline, ...): after the scene, so
                // hidden parts can be dimmed; before debug lines, so they stay on top
                ui.sceneView.DrawSceneOverlays();

                // Skeleton overlay: queued before Draw so this view shows it this frame
                if (ui.showSkeletons)
                    SkeletonDebug::Draw(scene, host.animation.Poses(), &host.skeletons, debugDraw);

                // Physics overlay + any shapes queued this frame (e.g. by game.dll).
                // Settings are driven by the editor's Debug menu. Draw only — the
                // shapes are aged once, after the last view (Advance below)
                if (debugDraw) debugDraw->Draw();

                renderer->EndView();
            }

            // ── Game view: the scene's primary camera, no editor overlays ─
            // (debug rendering only if its toolbar's "Debug" toggle is on)
            // Skipped while the panel is closed or a hidden tab, or with no camera
            if (ui.gameView.WantsRender()) {
                renderer->BeginView(ui.gameView.GetView());
                if (ui.gameView.ApplyCamera()) {
                    RenderSystem::Draw(scene, &host.meshes, &host.materials, &host.textures, renderer,
                                       &host.animation.Poses(), &host.environments);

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
        // Plugins first, while everything they can call still works
        plugins.Shutdown();

        // Closing while playing: destroy the bodies and put the authored scene
        // back, while physics and the registries are all still alive
        if (!playController.IsEditing()) playController.Stop();

        // Cursor back and ImGui's mouse / keyboard on, while ImGui still exists
        ui.gameView.ReleaseInputFocus();

        // game.dll first, while every module it may use is alive
        host.ShutdownGame();
        scripting = nullptr;

        // Hot reload stops before the registries it feeds are released
        assetReloader.Shutdown();
        host.ReleaseAssets(); // registries + debug draw, renderer still alive
        debugDraw = nullptr;

        // Stop the asset watcher before draining the GPU (and give ImGui its
        // keyboard back first, in case a press-to-bind was listening)
        bindingsEditor.StopCapture();
        ui.Shutdown();

        // Drains the GPU, then audio, physics, scene, renderer, input,
        // platform. (The ImGui command list and heap are released with
        // EditorApp, after the GPU is idle — same as before Phase 22.)
        host.ShutdownModules();
        platform = nullptr;
        renderer = nullptr;
        scene    = nullptr;
        audio    = nullptr;
        input    = nullptr;
    }
};

// ── Entry point ───────────────────────────────────────────────────────────

int main(const int argc, char* argv[]) {
    // Install before any DLL loads so crashes in module constructors and
    // hot-reloaded game code are also caught and dumped.
    InstallCrashHandler();

    // Tee stdout/stderr into the Console panel and logs/editor.log. Started before any module loads
    // so startup logs are captured; declared before the app so it outlives it.
    LogCapture logCapture;
    if (!logCapture.Start({.file = LogCapture::DefaultFile()}))
        printf("Warning: log capture unavailable — Console panel will stay empty\n");

    // Where the project is: --project <dir>, a project next to editor.exe (an
    // engine package), or the repository's game/ (EditorPaths). Before
    // anything reads a project path.
    {
        const std::vector<std::string> args(argv + 1, argv + argc);
        const EditorPaths::Defaults    defaults{NOX_DEFAULT_PROJECT_DIR, NOX_DEFAULT_STATE_ROOT};
        const auto hasProjectFile = [](const std::string& dir) {
            std::error_code error;
            return std::filesystem::is_regular_file(dir + "/project.noxproject", error);
        };
        EditorPaths paths;
        std::string error;
        if (!EditorPaths::Resolve(args, ExecutableDirectory(), defaults, hasProjectFile, &paths, &error)) {
            Log::Error("{} (usage: editor.exe [--project <folder with project.noxproject>])", error);
            return 1;
        }
        EditorPaths::SetCurrent(paths);
        Log::Info("Project: {} ({})", paths.projectDir, paths.source);
    }

    auto app = std::make_unique<EditorApp>();
    app->logCapture = &logCapture;

    if (!app->Init()) return 1;

    app->RunLoop();
    app->Shutdown();
    app.reset();

    logCapture.Stop();

    return 0;
}