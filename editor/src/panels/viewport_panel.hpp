#pragma once

#include "i_panel.hpp"
#include "i_renderer.hpp"
#include "i_platform.hpp"
#include "editor_camera.hpp"
#include <imgui.h>
#include <d3d12.h>

// ── ViewportPanel ──────────────────────────────────────────────────────────
// Displays the offscreen render target and drives the editor camera.
// Camera only moves when the viewport is hovered and right-click is held.

class ViewportPanel : public IPanel {
public:
    void SetOffscreenHandles(const D3D12_CPU_DESCRIPTOR_HANDLE cpu, const D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        m_offscreenCpu = cpu;
        m_offscreenSrv = gpu;
    }

    void SetRenderer(IRenderer* renderer) { m_renderer = renderer; }
    void SetPlatform(IPlatform* platform) { m_platform = platform; }

    // Returns the current state of the physics debug draw toggle.
    // The editor main loop reads this each frame and forwards it to the game module:
    //   scripting->GetGame()->SetDebugFlags(ui.viewport.IsDebugDrawPhysics());
    [[nodiscard]] bool IsDebugDrawPhysics() const { return m_debugDrawPhysics; }

    // Returns the content region size measured last frame.
    [[nodiscard]] ImVec2 GetSize() const { return m_lastSize; }

    // Public camera so editor_ui can expose it if needed
    EditorCamera camera;

    void Draw() override;
    void Update(float deltaTime);

private:
    D3D12_CPU_DESCRIPTOR_HANDLE m_offscreenCpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE m_offscreenSrv = {};
    ImVec2 m_lastSize = {1.f, 1.f};
    IRenderer* m_renderer = nullptr;
    IPlatform* m_platform = nullptr;
    bool    m_hovered           = false;
    bool    m_debugDrawPhysics  = true;   // on by default; toggle via the overlay checkbox
    bool    m_cameraWasActive   = false;  // zeroes delta on the first active frame (RMB just pressed)
    int32_t m_lastMouseX        = 0;
    int32_t m_lastMouseY        = 0;
};