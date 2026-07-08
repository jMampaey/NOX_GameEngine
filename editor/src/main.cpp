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

using Microsoft::WRL::ComPtr;

// ── ImGui Win32 message hook ───────────────────────────────────────────────
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

static HWND g_hwnd = nullptr;
static WNDPROC g_original_wndproc = nullptr;

static LRESULT CALLBACK EditorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    return CallWindowProcW(g_original_wndproc, hwnd, msg, wp, lp);
}

int main() {
    // ── Load platform ──────────────────────────────────────────────────────
    HMODULE platform_lib = LoadLibraryA("engine.platform.dll");
    if (!platform_lib) {
        printf("Failed to load engine.platform.dll\n");
        return 1;
    }

    auto create_platform = reinterpret_cast<IPlatform*(*)()>(GetProcAddress(platform_lib, "CreatePlatform"));
    auto destroy_platform = reinterpret_cast<void(*)(IPlatform*)>(GetProcAddress(platform_lib, "DestroyPlatform"));
    if (!create_platform || !destroy_platform) {
        printf("Failed to resolve platform functions\n");
        return 1;
    }

    // ── Load renderer ──────────────────────────────────────────────────────
    HMODULE renderer_lib = LoadLibraryA("engine.renderer.dll");
    if (!renderer_lib) {
        printf("Failed to load engine.renderer.dll\n");
        return 1;
    }

    auto create_renderer = reinterpret_cast<IRenderer*(*)()>(GetProcAddress(renderer_lib, "CreateRenderer"));
    auto destroy_renderer = reinterpret_cast<void(*)(IRenderer*)>(GetProcAddress(renderer_lib, "DestroyRenderer"));
    if (!create_renderer || !destroy_renderer) {
        printf("Failed to resolve renderer functions\n");
        return 1;
    }

    // ── Load scene ─────────────────────────────────────────────────────────
    HMODULE scene_lib = LoadLibraryA("engine.scene.dll");
    if (!scene_lib) {
        printf("Failed to load engine.scene.dll\n");
        return 1;
    }

    auto create_scene = reinterpret_cast<IScene*(*)()>(GetProcAddress(scene_lib, "CreateScene"));
    auto destroy_scene = reinterpret_cast<void(*)(IScene*)>(GetProcAddress(scene_lib, "DestroyScene"));
    if (!create_scene || !destroy_scene) {
        printf("Failed to resolve scene functions\n");
        return 1;
    }

    // ── Load scripting ─────────────────────────────────────────────────────
    HMODULE scripting_lib = LoadLibraryA("engine.scripting.dll");
    if (!scripting_lib) {
        printf("Failed to load engine.scripting.dll\n");
        return 1;
    }

    auto create_scripting = reinterpret_cast<IScripting*(*)()>(GetProcAddress(scripting_lib, "CreateScripting"));
    auto destroy_scripting = reinterpret_cast<void(*)(IScripting*)>(GetProcAddress(scripting_lib, "DestroyScripting"));
    if (!create_scripting || !destroy_scripting) {
        printf("Failed to resolve scripting functions\n");
        return 1;
    }

    // ── Load physics ───────────────────────────────────────────────────────
    HMODULE physics_lib = LoadLibraryA("engine.physics.dll");
    if (!physics_lib) {
        printf("Failed to load engine.physics.dll\n");
        return 1;
    }

    auto create_physics = reinterpret_cast<IPhysics*(*)()>(GetProcAddress(physics_lib, "CreatePhysics"));
    auto destroy_physics = reinterpret_cast<void(*)(IPhysics*)>(GetProcAddress(physics_lib, "DestroyPhysics"));
    if (!create_physics || !destroy_physics) {
        printf("Failed to resolve physics functions\n");
        return 1;
    }

    // ── Load audio ─────────────────────────────────────────────────────────
    HMODULE audio_lib = LoadLibraryA("engine.audio.dll");
    if (!audio_lib) {
        printf("Failed to load engine.audio.dll\n");
        return 1;
    }

    auto create_audio = reinterpret_cast<IAudio*(*)()>(GetProcAddress(audio_lib, "CreateAudio"));
    auto destroy_audio = reinterpret_cast<void(*)(IAudio*)>(GetProcAddress(audio_lib, "DestroyAudio"));
    if (!create_audio || !destroy_audio) {
        printf("Failed to resolve audio functions\n");
        return 1;
    }

    // ── Open window ────────────────────────────────────────────────────────
    IPlatform* platform = create_platform();
    if (!platform->OpenWindow("Nox Editor", 1280, 720)) {
        printf("Failed to open window\n");
        return 1;
    }

    g_hwnd = static_cast<HWND>(platform->GetWindowHandle());

    // ── Init renderer ──────────────────────────────────────────────────────
    IRenderer* renderer = create_renderer();
    if (!renderer->Init(g_hwnd, 1280, 720)) {
        printf("Failed to init renderer\n");
        return 1;
    }

    // ── Init scene ─────────────────────────────────────────────────────────
    IScene* scene = create_scene();
    scene->Init();

    // ── Init physics ───────────────────────────────────────────────────────
    IPhysics* physics = create_physics();
    if (!physics->Init({0.f, -9.8f, 0.f})) {
        printf("Failed to init physics\n");
        return 1;
    }

    BodyID floor_body = physics->CreateBody({
        .shape = ShapeType::Box, .position = {0.f, -1.f, 0.f}, .half_extents = {10.f, 0.5f, 10.f}, .is_static = true
    });

    BodyID box_body = physics->CreateBody({
        .shape = ShapeType::Box, .position = {0.f, 5.f, 0.f}, .half_extents = {0.5f, 0.5f, 0.5f}, .mass = 1.f,
        .is_static = false
    });

    EntityID floor_entity = scene->CreateEntity("Floor");
    EntityID box_entity = scene->CreateEntity("Box");
    scene->SetLocalPosition(floor_entity, {0.f, -1.f, 0.f});
    scene->SetLocalPosition(box_entity, {0.f, 5.f, 0.f});

    // ── Init audio ─────────────────────────────────────────────────────────
    IAudio* audio = create_audio();
    if (!audio->Init(1.0f)) {
        printf("Failed to init audio\n");
        return 1;
    }

    // ── Init scripting ─────────────────────────────────────────────────────
    IScripting* scripting = create_scripting();
    scripting->Init();

    if (!scripting->LoadGame("game.dll")) printf("Warning: game.dll not loaded — hot reload unavailable\n");

    // ── Get D3D12 device from renderer ─────────────────────────────────────
    ComPtr<ID3D12Device> device;
    device.Attach(static_cast<ID3D12Device*>(renderer->GetDevice()));
    device->AddRef();

    // ── Create shared SRV heap ─────────────────────────────────────────────
    ComPtr<ID3D12DescriptorHeap> srv_heap;
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = 2;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&srv_heap));
    }

    const uint32_t srv_descriptor_size = device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    D3D12_CPU_DESCRIPTOR_HANDLE font_cpu = srv_heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE font_gpu = srv_heap->GetGPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE offscreen_cpu = {font_cpu.ptr + srv_descriptor_size};
    D3D12_GPU_DESCRIPTOR_HANDLE offscreen_gpu = {font_gpu.ptr + srv_descriptor_size};

    renderer->CopyOffscreenSRVTo(&offscreen_cpu);

    // ── Create ImGui command allocators (one per frame) and list ──────────
    ComPtr<ID3D12CommandAllocator> imgui_allocators[2];
    ComPtr<ID3D12GraphicsCommandList> imgui_cmd_list;

    device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[0]));
    device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocators[1]));
    device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, imgui_allocators[0].Get(), nullptr,
                              IID_PPV_ARGS(&imgui_cmd_list));
    imgui_cmd_list->Close();

    // ── Subclass window to forward messages to ImGui ───────────────────────
    g_original_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC,
                                                                     reinterpret_cast<LONG_PTR>(EditorWndProc)));

    // ── Init EditorUI ──────────────────────────────────────────────────────
    EditorUI ui;
    if (!ui.Init(g_hwnd, device.Get(), 2, DXGI_FORMAT_R8G8B8A8_UNORM, srv_heap.Get(), font_cpu, font_gpu)) {
        printf("Failed to init EditorUI\n");
        return 1;
    }

    ui.SetScene(scene);
    ui.SetRenderer(renderer);
    ui.SetOffscreenHandles(offscreen_cpu, offscreen_gpu);

    printf("Editor running...\n");

    uint32_t win_width = 1280;
    uint32_t win_height = 720;
    uint32_t prev_width = win_width;
    uint32_t prev_height = win_height;

    LARGE_INTEGER perf_freq, perf_prev;
    QueryPerformanceFrequency(&perf_freq);
    QueryPerformanceCounter(&perf_prev);

    // ── Main loop ──────────────────────────────────────────────────────────
    while (!platform->ShouldClose()) {
        // ── Delta time ─────────────────────────────────────────────────────
        LARGE_INTEGER perf_now;
        QueryPerformanceCounter(&perf_now);
        float dt = static_cast<float>(perf_now.QuadPart - perf_prev.QuadPart) / static_cast<float>(perf_freq.QuadPart);
        dt = (dt > 0.1f) ? 0.1f : dt;
        perf_prev = perf_now;

        platform->PollEvents();
        if (platform->IsKeyDown(KeyCode::Escape)) break;

        // ── Hot reload check ───────────────────────────────────────────────
        scripting->Tick();

        // ── Update gameplay ────────────────────────────────────────────────
        if (IGameModule* game = scripting->GetGame()) game->Update(dt);

        // ── Step physics ───────────────────────────────────────────────────
        physics->Step(dt);

        {
            vec3 pos, rot;
            physics->GetTransform(box_body, &pos, &rot);
            scene->SetLocalPosition(box_entity, pos);
            scene->SetLocalRotation(box_entity, rot);
        }

        // ── Update audio ───────────────────────────────────────────────────
        audio->Update();

        // ── Window resize ──────────────────────────────────────────────────
        RECT client_rect;
        GetClientRect(g_hwnd, &client_rect);
        win_width = static_cast<uint32_t>(client_rect.right - client_rect.left);
        win_height = static_cast<uint32_t>(client_rect.bottom - client_rect.top);

        if (win_width != prev_width || win_height != prev_height) {
            renderer->Resize(win_width, win_height);
            prev_width = win_width;
            prev_height = win_height;
        }

        // ── Offscreen resize ───────────────────────────────────────────────
        ImVec2 vp_size = ui.GetViewportSize();
        if (vp_size.x >= 1.f && vp_size.y >= 1.f) {
            if (renderer->ResizeOffscreen(static_cast<uint32_t>(vp_size.x), static_cast<uint32_t>(vp_size.y))) {
                renderer->CopyOffscreenSRVTo(&offscreen_cpu);
            }
        }

        // ── Render ─────────────────────────────────────────────────────────
        renderer->BeginFrame();
        renderer->Clear(0.1f, 0.1f, 0.15f);

        renderer->BeginOffscreen();
        renderer->EndOffscreen();

        // ── ImGui ──────────────────────────────────────────────────────────
        const uint32_t frame_index = renderer->GetFrameIndex();
        imgui_allocators[frame_index]->Reset();
        imgui_cmd_list->Reset(imgui_allocators[frame_index].Get(), nullptr);

        D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
        renderer->GetCurrentRTV(&rtv);
        imgui_cmd_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

        D3D12_VIEWPORT vp = {0.f, 0.f, (float) win_width, (float) win_height, 0.f, 1.f};
        D3D12_RECT scissor = {0, 0, (LONG) win_width, (LONG) win_height};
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

    // ── Cleanup ────────────────────────────────────────────────────────────

    // Flush the GPU before releasing any resources ImGui or the renderer own
    renderer->Shutdown();

    // Now it's safe to tear down ImGui — GPU is drained
    ui.Shutdown();

    scripting->Shutdown();
    destroy_scripting(scripting);
    FreeLibrary(scripting_lib);

    audio->Shutdown();
    destroy_audio(audio);
    FreeLibrary(audio_lib);

    physics->DestroyBody(box_body);
    physics->DestroyBody(floor_body);
    physics->Shutdown();
    destroy_physics(physics);
    FreeLibrary(physics_lib);

    scene->Shutdown();
    destroy_scene(scene);
    FreeLibrary(scene_lib);

    // renderer is already shut down — just destroy and free
    destroy_renderer(renderer);
    FreeLibrary(renderer_lib);

    platform->Shutdown();
    destroy_platform(platform);
    FreeLibrary(platform_lib);

    return 0;
}
