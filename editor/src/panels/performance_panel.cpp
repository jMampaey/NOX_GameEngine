#include "performance_panel.hpp"
#include <imgui.h>
#include <cstdio>

void PerformancePanel::PushFrameTime(const float cpu_dt, const float gpu_ms) {
    m_cpuSamples[m_offset] = cpu_dt * 1000.f;
    m_gpuSamples[m_offset] = gpu_ms;
    m_offset = (m_offset + 1) % HISTORY;

    m_cpuWorst = 0.f;
    m_gpuWorst = 0.f;
    for (int i = 0; i < HISTORY; ++i) {
        if (m_cpuSamples[i] > m_cpuWorst) m_cpuWorst = m_cpuSamples[i];
        if (m_gpuSamples[i] > m_gpuWorst) m_gpuWorst = m_gpuSamples[i];
    }
}

void PerformancePanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    const int last = (m_offset - 1 + HISTORY) % HISTORY;
    const float cpu_ms = m_cpuSamples[last];
    const float gpu_ms = m_gpuSamples[last];
    const float cpu_fps = cpu_ms > 0.f ? 1000.f / cpu_ms : 0.f;

    // ── CPU ────────────────────────────────────────────────────────────────
    ImGui::Text("CPU  %.2f ms  (%.0f fps)", cpu_ms, cpu_fps);
    ImGui::Text("     worst %.2f ms over %d frames", m_cpuWorst, HISTORY);

    char cpu_overlay[32];
    snprintf(cpu_overlay, sizeof(cpu_overlay), "%.1f ms", cpu_ms);
    const float cpu_max = m_cpuWorst > 0.f ? m_cpuWorst * 1.1f : 33.f;
    ImGui::PlotLines("##cpu", m_cpuSamples, HISTORY, m_offset, cpu_overlay, 0.f, cpu_max,
                     ImVec2(ImGui::GetContentRegionAvail().x, 55.f));

    ImGui::Spacing();

    // ── GPU ────────────────────────────────────────────────────────────────
    ImGui::Text("GPU  %.2f ms", gpu_ms);
    ImGui::Text("     worst %.2f ms over %d frames", m_gpuWorst, HISTORY);

    char gpu_overlay[32];
    snprintf(gpu_overlay, sizeof(gpu_overlay), "%.1f ms", gpu_ms);
    const float gpu_max = m_gpuWorst > 0.f ? m_gpuWorst * 1.1f : 33.f;
    ImGui::PlotLines("##gpu", m_gpuSamples, HISTORY, m_offset, gpu_overlay, 0.f, gpu_max,
                     ImVec2(ImGui::GetContentRegionAvail().x, 55.f));

    ImGui::End();
}