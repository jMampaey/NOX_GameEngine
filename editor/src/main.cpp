#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>

#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "editor_ui.hpp"

using Microsoft::WRL::ComPtr;

// ── ImGui Win32 message hook ───────────────────────────────────────────────
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

static HWND    g_hwnd             = nullptr;
static WNDPROC g_original_wndproc = nullptr;

static LRESULT CALLBACK EditorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
        return true;
    return CallWindowProcW(g_original_wndproc, hwnd, msg, wp, lp);
}

int main()
{
    // ── Load platform ──────────────────────────────────────────────────────
    HMODULE platform_lib = LoadLibraryA("engine.platform.dll");
    if (!platform_lib) { printf("Failed to load engine.platform.dll\n"); return 1; }

    auto create_platform  = reinterpret_cast<IPlatform*(*)()>(GetProcAddress(platform_lib, "CreatePlatform"));
    auto destroy_platform = reinterpret_cast<void(*)(IPlatform*)>(GetProcAddress(platform_lib, "DestroyPlatform"));
    if (!create_platform || !destroy_platform) { printf("Failed to resolve platform functions\n"); return 1; }

    // ── Load renderer ──────────────────────────────────────────────────────
    HMODULE renderer_lib = LoadLibraryA("engine.renderer.dll");
    if (!renderer_lib) { printf("Failed to load engine.renderer.dll\n"); return 1; }

    auto create_renderer  = reinterpret_cast<IRenderer*(*)()>(GetProcAddress(renderer_lib, "CreateRenderer"));
    auto destroy_renderer = reinterpret_cast<void(*)(IRenderer*)>(GetProcAddress(renderer_lib, "DestroyRenderer"));
    if (!create_renderer || !destroy_renderer) { printf("Failed to resolve renderer functions\n"); return 1; }

    // ── Load scene ─────────────────────────────────────────────────────────
    HMODULE scene_lib = LoadLibraryA("engine.scene.dll");
    if (!scene_lib) { printf("Failed to load engine.scene.dll\n"); return 1; }

    auto create_scene  = reinterpret_cast<IScene*(*)()>(GetProcAddress(scene_lib, "CreateScene"));
    auto destroy_scene = reinterpret_cast<void(*)(IScene*)>(GetProcAddress(scene_lib, "DestroyScene"));
    if (!create_scene || !destroy_scene) { printf("Failed to resolve scene functions\n"); return 1; }

    // ── Open window ────────────────────────────────────────────────────────
    IPlatform* platform = create_platform();
    if (!platform->OpenWindow("Nox Editor", 1280, 720)) { printf("Failed to open window\n"); return 1; }

    g_hwnd = static_cast<HWND>(platform->GetWindowHandle());

    // ── Init renderer ──────────────────────────────────────────────────────
    IRenderer* renderer = create_renderer();
    if (!renderer->Init(g_hwnd, 1280, 720)) { printf("Failed to init renderer\n"); return 1; }

    // ── Init scene and create test entities ────────────────────────────────
    IScene* scene = create_scene();
    scene->Init();

    EntityID root_a  = scene->CreateEntity("Root A");
    EntityID root_b  = scene->CreateEntity("Root B");
    EntityID child_a = scene->CreateEntity("Child A");
    EntityID child_b = scene->CreateEntity("Child B");
    EntityID grandchild = scene->CreateEntity("Grandchild");

    scene->SetParent(child_a,    root_a);
    scene->SetParent(child_b,    root_a);
    scene->SetParent(grandchild, child_a);

    scene->SetLocalPosition(root_a,  { 1.f, 0.f, 0.f });
    scene->SetLocalPosition(child_a, { 0.f, 2.f, 0.f });

    // ── Get the renderer's D3D12 device ────────────────────────────────────
    ComPtr<ID3D12Device> device;
    device.Attach(static_cast<ID3D12Device*>(renderer->GetDevice()));
    device->AddRef();

    // ── Create command allocator and list for ImGui ────────────────────────
    ComPtr<ID3D12CommandAllocator>    imgui_allocator;
    ComPtr<ID3D12GraphicsCommandList> imgui_cmd_list;
    device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imgui_allocator));
    device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        imgui_allocator.Get(), nullptr, IID_PPV_ARGS(&imgui_cmd_list));
    imgui_cmd_list->Close();

    // ── Create SRV heap for ImGui's font texture ───────────────────────────
    ComPtr<ID3D12DescriptorHeap> srv_heap;
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {};
        desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = 1;
        desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&srv_heap));
    }

    // ── Subclass window to forward messages to ImGui ───────────────────────
    g_original_wndproc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(EditorWndProc)));

    // ── Init EditorUI ──────────────────────────────────────────────────────
    EditorUI ui;
    if (!ui.Init(
        g_hwnd, device.Get(), 2,
        DXGI_FORMAT_R8G8B8A8_UNORM,
        srv_heap.Get(),
        srv_heap->GetCPUDescriptorHandleForHeapStart(),
        srv_heap->GetGPUDescriptorHandleForHeapStart()))
    {
        printf("Failed to init EditorUI\n");
        return 1;
    }

    ui.SetScene(scene);

    printf("Editor running...\n");

    uint32_t win_width  = 1280;
    uint32_t win_height = 720;
    uint32_t prev_width  = win_width;
    uint32_t prev_height = win_height;

    // ── Main loop ──────────────────────────────────────────────────────────
    while (!platform->ShouldClose())
    {
        platform->PollEvents();
        if (platform->IsKeyDown(KeyCode::Escape)) break;

        RECT client_rect;
        GetClientRect(g_hwnd, &client_rect);
        win_width  = static_cast<uint32_t>(client_rect.right  - client_rect.left);
        win_height = static_cast<uint32_t>(client_rect.bottom - client_rect.top);

        if (win_width != prev_width || win_height != prev_height)
        {
            renderer->Resize(win_width, win_height);
            prev_width  = win_width;
            prev_height = win_height;
        }

        renderer->BeginFrame();
        renderer->Clear(0.1f, 0.1f, 0.15f);

        imgui_allocator->Reset();
        imgui_cmd_list->Reset(imgui_allocator.Get(), nullptr);

        D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
        renderer->GetCurrentRTV(&rtv);
        imgui_cmd_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

        D3D12_VIEWPORT vp      = { 0.f, 0.f, (float)win_width, (float)win_height, 0.f, 1.f };
        D3D12_RECT     scissor = { 0, 0, (LONG)win_width, (LONG)win_height };
        imgui_cmd_list->RSSetViewports(1, &vp);
        imgui_cmd_list->RSSetScissorRects(1, &scissor);

        ID3D12DescriptorHeap* heaps[] = { srv_heap.Get() };
        imgui_cmd_list->SetDescriptorHeaps(1, heaps);

        ui.BeginFrame();
        ui.EndFrame(imgui_cmd_list.Get());

        imgui_cmd_list->Close();
        renderer->SubmitCommandList(imgui_cmd_list.Get());
        renderer->EndFrame();
    }

    // ── Cleanup ───────────────────────────────────────────────────────────
    ui.Shutdown();

    scene->Shutdown();
    destroy_scene(scene);
    FreeLibrary(scene_lib);

    renderer->Shutdown();
    destroy_renderer(renderer);
    FreeLibrary(renderer_lib);

    platform->Shutdown();
    destroy_platform(platform);
    FreeLibrary(platform_lib);

    return 0;
}