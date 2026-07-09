#pragma once

#include "i_panel.hpp"

// ── PerformancePanel ───────────────────────────────────────────────────────
// Displays a rolling CPU frame-time graph using ImGui::PlotLines.
// Call PushFrameTime(deltaTime) once per frame from the main loop before Draw()

class PerformancePanel : public IPanel {
public:
    static constexpr auto HISTORY = 120; // Number of samples kept

    // Feed the current frame delta (seconds) from the main loop
    void PushFrameTime(float deltaTime);

    void Draw() override;

private:
    float m_samples[HISTORY] = {};
    int m_offset = 0; // ring buffer write head
    float m_worst = 0.0f; // rolling worst over current buffer
};
