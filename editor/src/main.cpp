#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>

#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "i_scripting.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "editor_ui.hpp"
#include "module_loader.hpp"

using Microsoft::WRL::ComPtr;

// ── ImGui Win32 message hook ───────────────────────────────────────────────
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

static HWND g_hwnd = nullptr;
static WNDPROC g_original_wndproc = nullptr;

static LRESULT CALLBACK EditorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    return CallWindowProcW(g_original_wndproc, hwnd, msg, wp, lp);
}

// ── EditorApp ─────────────────────────────────────────────────────────────

struct EditorApp {
    // ── Modules ───────────────────────────────────────────────────────────
    ScopedModule<IPlatform> platformMod;
    ScopedModule<IRenderer> rendererMod;
    ScopedModule<IScene> sceneMod;
    ScopedModule<IScripting> scriptingMod;
    ScopedModule<IPhysics> physicsMod;
    ScopedModule<IAudio> audioMod;

    // ── Module instances ──────────────────────────────────────────────────
    IPlatform* platform = nullptr;
    IRenderer* renderer = nullptr;
    IScene* scene = nullptr;
    IScripting* scripting = nullptr;
    IPhysics* physics = nullptr;
    IAudio* audio = nullptr;

    // ── D3D12 / ImGui resources ───────────────────────────────────────────
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12DescriptorHeap> srv_heap;
    ComPtr<ID3D12CommandAllocator> imgui_allocators[2];
    ComPtr<ID3D12GraphicsCommandList> imgui_cmd_list;

    D3D12_CPU_DESCRIPTOR_HANDLE offscreen_cpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE offscreen_gpu = {};

    EditorUI ui;

    // ── Scene objects ─────────────────────────────────────────────────────
    BodyID floor_body = INVALID_BODY;
    BodyID box_body = INVALID_BODY;
    EntityID floor_entity = INVALID_ENTITY;
    EntityID box_entity = INVALID_ENTITY;

    // ── Window state ──────────────────────────────────────────────────────
    uint32_t win_width = 1280;
    uint32_t win_height = 720;

    // ─────────────────────────────────────────────────────────────────────

    bool LoadModules() {
        if (!platformMod.Load("engine.platform.dll", "CreatePlatform", "DestroyPlatform")) return false;
        if (!rendererMod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer")) return false;
        if (!sceneMod.Load("engine.scene.dll", "CreateScene", "DestroyScene")) return false;
        if (!scriptingMod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting")) return false;
        if (!physicsMod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics")) return false;
        if (!audioMod.Load("engine.audio.dll", "CreateAudio", "DestroyAudio")) return false;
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

        // ── Renderer ──────────────────────────────────────────────────────
        renderer = rendererMod.Create();
        if (!renderer->Init(g_hwnd, win_width, win_height)) {
            printf("Failed to init renderer\n");
            return false;
        }

        // ── Scene ─────────────────────────────────────────────────────────
        scene = sceneMod.Create();
        scene->Init();

        // ── Physics ───────────────────────────────────────────────────────
        physics = physicsMod.Create();
        if (!physics->Init({0.f, -9.8f, 0.f})) {
            printf("Failed to init physics\n");
            return false;
        }

        floor_body = physics->CreateBody({
            .shape = ShapeType::Box, .position = {0.f, -1.f, 0.f}, .half_extents = {10.f, 0.5f, 10.f}, .is_static = true
        });
        box_body = physics->CreateBody({
            .shape = ShapeType::Box, .position = {0.f, 5.f, 0.f}, .half_extents = {0.5f, 0.5f, 0.5f}, .mass = 1.f,
            .is_static = false
        });

        floor_entity = scene->CreateEntity("Floor");
        box_entity = scene->CreateEntity("Box");
        scene->SetLocalPosition(floor_entity, {0.f, -1.f, 0.f});
        scene->SetLocalPosition(box_entity, {0.f, 5.f, 0.f});

        // ── Audio ─────────────────────────────────────────────────────────
        audio = audioMod.Create();
        if (!audio->Init(1.0f)) {
            printf("Failed to init audio\n");
            return false;
        }

        // ── Scripting ─────────────────────────────────────────────────────
        scripting = scriptingMod.Create();
        scripting->Init();
        if (!scripting->LoadGame("game.dll")) printf("Warning: game.dll not loaded — hot reload unavailable\n");

        // ── D3D12 device ──────────────────────────────────────────────────
        device.Attach(static_cast<ID3D12Device*>(renderer->GetDevice()));
        device->AddRef();

        // ── Shared SRV heap ───────────────────────────────────────────────
        {
            D3D12_DESCRIPTOR_HEAP_DESC desc = {};
            desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors = 2;
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&srv_heap));
        }

        const uint32_t srv_descriptor_size = device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        const D3D12_CPU_DESCRIPTOR_HANDLE font_cpu = srv_heap->GetCPUDescriptorHandleForHeapStart();
        const D3D12_GPU_DESCRIPTOR_HANDLE font_gpu = srv_heap->GetGPUDescriptorHandleForHeapStart();
        offscreen_cpu = {font_cpu.ptr + srv_descriptor_size};
        offscreen_gpu = {font_gpu.ptr + srv_descriptor_size};

        renderer->CopyOffscreenSRVTo(&offscreen_cpu);

        // ── ImGui command allocators and list ─────────────────────────────
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[0]));
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[1]));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, imgui_allocators[0].Get(), nullptr,
                                  IID_PPV_ARGS(&imgui_cmd_list));
        imgui_cmd_list->Close();

        // ── Subclass window for ImGui ─────────────────────────────────────
        g_original_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditorWndProc)));

        // ── EditorUI ──────────────────────────────────────────────────────
        if (!ui.Init(g_hwnd, device.Get(), 2, DXGI_FORMAT_R8G8B8A8_UNORM, srv_heap.Get(), font_cpu, font_gpu)) {
            printf("Failed to init EditorUI\n");
            return false;
        }

        ui.SetScene(scene);
        ui.SetRenderer(renderer);
        ui.SetOffscreenHandles(offscreen_cpu, offscreen_gpu);

        return true;
    }

    void RunLoop() {
        printf("Editor running...\n");

        uint32_t prev_width = win_width;
        uint32_t prev_height = win_height;

        LARGE_INTEGER perf_freq, perf_prev;
        QueryPerformanceFrequency(&perf_freq);
        QueryPerformanceCounter(&perf_prev);

        while (!platform->ShouldClose()) {
            // ── Delta time ─────────────────────────────────────────────────
            LARGE_INTEGER perf_now;
            QueryPerformanceCounter(&perf_now);
            float dt = static_cast<float>(perf_now.QuadPart - perf_prev.QuadPart) / static_cast<float>(perf_freq.
                           QuadPart);
            dt = (dt > 0.1f) ? 0.1f : dt;
            perf_prev = perf_now;

            platform->PollEvents();
            if (platform->IsKeyDown(KeyCode::Escape)) break;

            // ── Hot reload check ───────────────────────────────────────────
            scripting->Tick();

            // ── Update gameplay ────────────────────────────────────────────
            if (IGameModule* game = scripting->GetGame()) game->Update(dt);

            // ── Step physics ───────────────────────────────────────────────
            physics->Step(dt);
            {
                vec3 pos, rot;
                physics->GetTransform(box_body, &pos, &rot);
                scene->SetLocalPosition(box_entity, pos);
                scene->SetLocalRotation(box_entity, rot);
            }

            // ── Update audio ───────────────────────────────────────────────
            audio->Update();

            // ── Window resize ──────────────────────────────────────────────
            RECT client_rect;
            GetClientRect(g_hwnd, &client_rect);
            win_width = static_cast<uint32_t>(client_rect.right - client_rect.left);
            win_height = static_cast<uint32_t>(client_rect.bottom - client_rect.top);

            if (win_width != prev_width || win_height != prev_height) {
                renderer->Resize(win_width, win_height);
                prev_width = win_width;
                prev_height = win_height;
            }

            // ── Offscreen resize ───────────────────────────────────────────
            if (const ImVec2 vp_size = ui.GetViewportSize(); vp_size.x >= 1.f && vp_size.y >= 1.f) {
                if (renderer->ResizeOffscreen(static_cast<uint32_t>(vp_size.x), static_cast<uint32_t>(vp_size.y))) {
                    renderer->CopyOffscreenSRVTo(&offscreen_cpu);
                }
            }

            // ── Render ─────────────────────────────────────────────────────
            renderer->BeginFrame();
            renderer->Clear(0.1f, 0.1f, 0.15f);
            renderer->BeginOffscreen();
            renderer->EndOffscreen();

            // ── ImGui ──────────────────────────────────────────────────────
            const uint32_t frame_index = renderer->GetFrameIndex();
            imgui_allocators[frame_index]->Reset();
            imgui_cmd_list->Reset(imgui_allocators[frame_index].Get(), nullptr);

            D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
            renderer->GetCurrentRTV(&rtv);
            imgui_cmd_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

            D3D12_VIEWPORT vp = {0.f, 0.f, static_cast<float>(win_width), static_cast<float>(win_height), 0.f, 1.f};
            D3D12_RECT scissor = {0, 0, static_cast<LONG>(win_width), static_cast<LONG>(win_height)};
            imgui_cmd_list->RSSetViewports(1, &vp);
            imgui_cmd_list->RSSetScissorRects(1, &scissor);

            ID3D12DescriptorHeap* heaps[] = {srv_heap.Get()};
            imgui_cmd_list->SetDescriptorHeaps(1, heaps);

            ui.BeginFrame();
            ui.EndFrame(imgui_cmd_list.Get());

            imgui_cmd_list->Close();
            renderer->SubmitCommandList(imgui_cmd_list.Get());
            renderer->EndFrame();
        }
    }

    void Shutdown() {
        // Flush the GPU before releasing any resources ImGui or the renderer own
        renderer->Shutdown();

        // Now it's safe to tear down ImGui — GPU is drained
        ui.Shutdown();

        scripting->Shutdown();
        scriptingMod.Destroy(scripting);

        audio->Shutdown();
        audioMod.Destroy(audio);

        physics->DestroyBody(box_body);
        physics->DestroyBody(floor_body);
        physics->Shutdown();
        physicsMod.Destroy(physics);

        scene->Shutdown();
        sceneMod.Destroy(scene);

        // renderer is already shut down — just destroy
        rendererMod.Destroy(renderer);

        platform->Shutdown();
        platformMod.Destroy(platform);

        // ScopedModule destructors free all HMODULE handles automatically
    }
};

// ── Entry point ───────────────────────────────────────────────────────────

int main() {
    EditorApp app;

    if (!app.LoadModules()) return 1;
    if (!app.InitGraphics()) return 1;

    app.RunLoop();
    app.Shutdown();

    return 0;
}
