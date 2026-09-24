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
#include "i_scene.hpp"
#include "i_renderer.hpp"
#include "i_platform.hpp"
#include "i_scripting.hpp"
#include "i_physics.hpp"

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

    void SetRenderer(IRenderer* renderer) { viewport.SetRenderer(renderer); }

    void SetPlatform(IPlatform* platform) { viewport.SetPlatform(platform); }

    // Wire up the scripting module so Update() can propagate debug flags to the
    // live game module each frame. Call once during setup alongside SetScene/SetRenderer.
    void SetScripting(IScripting* scripting) { m_scripting = scripting; }

    void SetMaterialRegistry(MaterialRegistry* materialRegistry) {
        inspector.SetMaterialRegistry(materialRegistry);
    }

    void SetOffscreenHandles(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        viewport.SetOffscreenHandles(cpu, gpu);
    }

    // Call once per frame before BeginFrame to update camera and push matrices.
    void Update(float dt) { viewport.Update(dt); }

    // Read by the editor's main loop each frame to drive the physics debug overlay.
    // Toggled via Debug > Physics in the main menu bar.
    // The overlay itself is drawn in main.cpp between BeginOffscreen and EndOffscreen
    // using physics->GetDebugBodies and renderer->DrawDebugBox directly — no game.dll
    // involvement, which avoids hot-reload vtable boundary issues.
    [[nodiscard]] bool IsPhysicsDebugEnabled() const { return m_debugDrawPhysics; }

    // Draws the physics collider overlay using the current Debug menu settings:
    //   - hue per shape (Box / Sphere / Capsule)
    //   - brightness per motion type (Dynamic bright, Kinematic medium, Static dim)
    //   - bodies whose motion type is toggled off in Debug > Physics are skipped
    // Does nothing if Debug > Physics is off or either pointer is null.
    // Must be called between renderer->BeginOffscreen and renderer->EndOffscreen.
    void DrawPhysicsDebug(IPhysics* physics, IRenderer* renderer);

    // Returns the viewport panel size from last frame.
    [[nodiscard]] ImVec2 GetViewportSize() const { return viewport.GetSize(); }

private:
    // Non-static: the menu bar reads and writes editor state (debug toggles).
    void SetupDockspace();
    void DrawMainMenuBar();

    AssetWatcher         m_assetWatcher;
    EventBus*            m_eventBus  = nullptr;
    IScripting*          m_scripting = nullptr;
    std::vector<IPanel*> m_panels;

    // ── Debug toggles (Debug menu) ────────────────────────────────────────
    bool m_debugDrawPhysics   = true; // master toggle; Debug > Physics
    bool m_debugDrawDynamic   = true; // per-type filters, only active while the master is on
    bool m_debugDrawStatic    = true;
    bool m_debugDrawKinematic = true;

    // Scratch buffer reused every frame by DrawPhysicsDebug (no per-frame allocation)
    static constexpr uint32_t kMaxDebugBodies = 4096;
    std::vector<DebugBodyInfo> m_debugBodies;
};