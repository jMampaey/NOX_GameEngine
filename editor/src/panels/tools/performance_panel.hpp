#pragma once

#include "editor_panel.hpp"
#include "i_renderer.hpp"

// ── PerformancePanel ───────────────────────────────────────────────────────
// Displays rolling CPU and GPU frame-time graphs using ImGui::PlotLines.
// Call PushFrameTime(cpu_dt, gpu_ms) once per frame from the main loop —
// samples keep being recorded while the panel is closed.
//
// Below the graphs, the GPU time per pass (IRenderer::GetPassTimings, Lighting
// step 7) in frame order: depth prepass, shading, tonemap and the overlays,
// summed over the views, averaged over 30 frames. Then the depth prepass
// switch and frustum culling (IRenderer::GetCullingStats): meshes drawn and
// culled last frame. Both checkboxes are for comparing and not saved: the
// prepass follows Project Settings > Rendering again when that setting
// changes, culling is on again next run.

class PerformancePanel : public EditorPanel {
public:
    static constexpr auto HISTORY = 120;

    PerformancePanel() : EditorPanel("Performance") {}

    // Feed the current CPU frame delta (seconds) and GPU frame time (ms).
    // gpu_ms comes from IRenderer::GetLastGPUFrameTimeMs().
    void PushFrameTime(float cpu_dt, float gpu_ms);

    // Optional: the per-pass table and the switches are only shown with a
    // renderer. Not const: the checkboxes switch it.
    void SetRenderer(IRenderer* renderer) { m_renderer = renderer; }

    void Draw() override;

private:
    void DrawPassTimings() const;
    void DrawDepthPrepass() const;
    void DrawCulling() const;

    IRenderer* m_renderer = nullptr;
    float m_cpuSamples[HISTORY] = {};
    float m_gpuSamples[HISTORY] = {};
    int m_offset = 0;
    float m_cpuWorst = 0.f;
    float m_gpuWorst = 0.f;
};