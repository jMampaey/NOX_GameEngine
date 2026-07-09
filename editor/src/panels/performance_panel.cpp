#include "performance_panel.hpp"
#include <imgui.h>
#include <cstdio>
#include <cfloat>

void PerformancePanel::PushFrameTime(float dt) {
    m_samples[m_offset] = dt * 1000.f; // convert to milliseconds
    m_offset = (m_offset + 1) % HISTORY;

    // Recompute worst over the whole buffer
    m_worst = 0.f;
    for (int i = 0; i < HISTORY; ++i) if (m_samples[i] > m_worst) m_worst = m_samples[i];
}

void PerformancePanel::Draw() {
    ImGui::Begin("Performance");

    // Current frame time is the sample just behind the write head
    const int last_idx = (m_offset - 1 + HISTORY) % HISTORY;
    const float current_ms = m_samples[last_idx];
    const float current_fps = current_ms > 0.f ? 1000.f / current_ms : 0.f;

    ImGui::Text("CPU  %.2f ms  (%.0f fps)", current_ms, current_fps);
    ImGui::Text("Worst %.2f ms over last %d frames", m_worst, HISTORY);

    // Scale the graph to the worst frame so spikes are visible
    const float graph_max = m_worst > 0.f ? m_worst * 1.1f : 33.f;

    char overlay[32];
    snprintf(overlay, sizeof(overlay), "%.1f ms", current_ms);

    ImGui::PlotLines("##cpu", m_samples, HISTORY, m_offset, overlay, 0.f, graph_max,
                     ImVec2(ImGui::GetContentRegionAvail().x, 60.f));

    ImGui::End();
}
