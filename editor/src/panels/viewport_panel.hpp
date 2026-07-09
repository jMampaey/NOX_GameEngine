#pragma once

#include "i_panel.hpp"
#include <imgui.h>
#include <d3d12.h>

// ── ViewportPanel ──────────────────────────────────────────────────────────
// Displays the offscreen render target as an ImGui image.
// Exposes GetSize() so main.cpp can drive ResizeOffscreen() each frame
// at the right time - before BeginOffscreen() records any commands.

class ViewportPanel : public IPanel {
public:
    void SetOffscreenHandles(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        m_offscreenCpu = cpu;
        m_offscreenSrv = gpu;
    }

    // Returns the content region size measured last frame.
    ImVec2 GetSize() const { return m_lastSize; }

    void Draw() override;

private:
    D3D12_CPU_DESCRIPTOR_HANDLE m_offscreenCpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE m_offscreenSrv = {};
    ImVec2 m_lastSize = {0.f, 0.f};
};
