#pragma once

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <d3d12.h>
#include <vector>

#include "i_panel.hpp"
#include "scene_tree_panel.hpp"
#include "inspector_panel.hpp"
#include "viewport_panel.hpp"
#include "performance_panel.hpp"
#include "assets_panel.hpp"
#include "asset_watcher.hpp"
#include "event_bus.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"
#include "i_scene.hpp"
#include "i_renderer.hpp"
#include "i_platform.hpp"

// ── EditorUI ───────────────────────────────────────────────────────────────
// Owns ImGui lifetime and the dockspace. Panels are registered via
// AddPanel() and drawn in order each frame.
// EditorUI itself holds concrete instances of the built-in panels so
// main.cpp can reach their setters directly.

struct EditorUI {
    // ── Built-in panels ───────────────────────────────────────────────────
    SceneTreePanel  sceneTree;
    InspectorPanel  inspector;
    ViewportPanel   viewport;
    PerformancePanel performance;
    AssetsPanel     assets;

    // ── Lifecycle ─────────────────────────────────────────────────────────
    bool Init(void* hwnd, ID3D12Device* device, int frame_count, DXGI_FORMAT rtv_format, ID3D12DescriptorHeap* srv_heap,
              D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu, D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu,
              EventBus* eventBus, const char* assetSourceDir, const char* assetOutputDir,
              TextureRegistry* textureRegistry = nullptr);

    void Shutdown();

    // ── Per-frame ─────────────────────────────────────────────────────────
    // Drains the asset watcher event queue and dispatches to EventBus before
    // beginning the ImGui frame. Must be called from the main thread.
    void BeginFrame();
    static void EndFrame(ID3D12GraphicsCommandList* commandList);

    // ── Convenience forwarding setters ────────────────────────────────────
    void SetScene(IScene* scene) {
        sceneTree.SetScene(scene);
        inspector.SetScene(scene);
    }

    void SetMaterialRegistry(MaterialRegistry* r) { inspector.SetMaterialRegistry(r); }

    void SetRenderer(IRenderer* renderer) { viewport.SetRenderer(renderer); }

    void SetPlatform(IPlatform* platform) { viewport.SetPlatform(platform); }

    void SetOffscreenHandles(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        viewport.SetOffscreenHandles(cpu, gpu);
    }

    // Call once per frame before BeginFrame to update camera and push matrices.
    void Update(float dt) { viewport.Update(dt); }

    // Returns the viewport panel size from last frame.
    [[nodiscard]] ImVec2 GetViewportSize() const { return viewport.GetSize(); }

private:
    static void SetupDockspace();
    static void DrawMainMenuBar();

    AssetWatcher         m_assetWatcher;
    EventBus*            m_eventBus = nullptr;
    std::vector<IPanel*> m_panels;
};