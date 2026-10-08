#pragma once

#include "editor_panel.hpp"

// ── PerformancePanel ───────────────────────────────────────────────────────
// Displays rolling CPU and GPU frame-time graphs using ImGui::PlotLines.
// Call PushFrameTime(cpu_dt, gpu_ms) once per frame from the main loop —
// samples keep being recorded while the panel is closed.

class PerformancePanel : public EditorPanel {
public:
    static constexpr auto HISTORY = 120;

    PerformancePanel() : EditorPanel("Performance") {}

    // Feed the current CPU frame delta (seconds) and GPU frame time (ms).
    // gpu_ms comes from IRenderer::GetLastGPUFrameTimeMs().
    void PushFrameTime(float cpu_dt, float gpu_ms);

    void Draw() override;

private:
    float m_cpuSamples[HISTORY] = {};
    float m_gpuSamples[HISTORY] = {};
    int m_offset = 0;
    float m_cpuWorst = 0.f;
    float m_gpuWorst = 0.f;
};