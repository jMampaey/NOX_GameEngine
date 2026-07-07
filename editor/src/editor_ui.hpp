#pragma once

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <d3d12.h>

#include "i_scene.hpp"
#include "i_renderer.hpp"
#include "types.hpp"

struct EditorUI {
    // Call once after the renderer is initialized
    bool Init(void* hwnd, ID3D12Device* device, int frame_count, DXGI_FORMAT rtv_format,
              ID3D12DescriptorHeap* srv_heap,
              D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu,
              D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu);

    void Shutdown();

    void SetScene(IScene* scene)         { m_scene    = scene;    }
    void SetRenderer(IRenderer* renderer){ m_renderer  = renderer; }
    void SetOffscreenHandles(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu);

    // Returns the viewport panel size measured last frame.
    // main.cpp calls this before BeginOffscreen() to resize the offscreen target
    // at a safe point — before any command lists have recorded against it.
    ImVec2 GetViewportSize() const { return m_lastViewportSize; }

    void BeginFrame();
    void EndFrame(ID3D12GraphicsCommandList* commandList);

private:
    void DrawMainMenuBar();
    void DrawViewport();
    void DrawSceneTree();
    void DrawInspector();
    void DrawEntityNode(EntityID id);

    IScene*    m_scene    = nullptr;
    IRenderer* m_renderer = nullptr;
    EntityID   m_selected = INVALID_ENTITY;

    D3D12_GPU_DESCRIPTOR_HANDLE m_offscreenSrv = {};
    D3D12_CPU_DESCRIPTOR_HANDLE m_offscreenCpu = {};

    // Cached panel size from the previous frame, used by main.cpp to drive
    // ResizeOffscreen() before BeginOffscreen() records any commands.
    ImVec2 m_lastViewportSize = {0.f, 0.f};
};