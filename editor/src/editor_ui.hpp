#pragma once

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <d3d12.h>

#include "i_scene.hpp"

struct EditorUI {
    // Call once after the renderer is initialized
    bool Init(void* hwnd, ID3D12Device* device, int frame_count, DXGI_FORMAT rtv_format, ID3D12DescriptorHeap* srv_heap,
              D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu, D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu);

    void Shutdown();

    void SetScene(IScene* scene) { m_scene = scene; }

    // Call at the start of each frame, before recording render commands
    void BeginFrame();

    // Call at the end of each frame - records ImGui draw tata into the command list
    void EndFrame(ID3D12GraphicsCommandList* commandList);

private:
    // Individual panels
    void DrawMainMenuBar();

    void DrawViewport();

    void DrawSceneTree();

    void DrawInspector();

    // Recursive helper for the scene tree
    void DrawEntityNode(EntityID id);

    IScene* m_scene = nullptr;
    EntityID m_selected = INVALID_ENTITY;
};
