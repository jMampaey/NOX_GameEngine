#include "performance_panel.hpp"
#include "culling_summary.hpp"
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

    DrawPassTimings();
    DrawDepthPrepass();
    DrawCulling();

    ImGui::End();
}

void PerformancePanel::DrawPassTimings() const {
    if (!m_renderer) return;

    ImGui::Spacing();
    ImGui::SeparatorText("GPU passes");

    PassTimings timings;
    if (!m_renderer->GetPassTimings(&timings)) {
        ImGui::TextDisabled("No pass timings yet");
        return;
    }

    // Pass, time, share of the frame. What isn't in a pass (ImGui, copies,
    // the gap between views) is the "Other" row, so the rows add up.
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##passes", 3, flags)) return;
    ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch, 2.f);
    ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_WidthStretch, 1.f);
    ImGui::TableSetupColumn("%", ImGuiTableColumnFlags_WidthStretch, 1.f);
    ImGui::TableHeadersRow();

    const auto row = [&](const char* name, const float ms, const bool dim) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (dim) ImGui::TextDisabled("%s", name);
        else ImGui::TextUnformatted(name);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", ms);
        ImGui::TableNextColumn();
        if (timings.frameMs > 0.f) ImGui::Text("%.0f", ms / timings.frameMs * 100.f);
        else ImGui::TextDisabled("-");
    };

    // In the order a frame runs them: depth prepass first, then shading
    float passes = 0.f;
    for (const RenderPass pass : kRenderPassFrameOrder) {
        const float ms = timings.Of(pass);
        passes += ms;
        row(RenderPassLabel(pass), ms, ms <= 0.f);
    }
    const float other = timings.frameMs > passes ? timings.frameMs - passes : 0.f;
    row("Other", other, true);

    ImGui::EndTable();
    ImGui::TextDisabled("Averaged over the last %u frames, all views", timings.frames);
}

void PerformancePanel::DrawDepthPrepass() const {
    if (!m_renderer) return;

    ImGui::Spacing();
    ImGui::SeparatorText("Depth prepass");

    // Not saved: Project Settings > Rendering sets it at startup and again
    // when that setting changes (RenderingSettingsSync)
    bool enabled = m_renderer->IsDepthPrepassEnabled();
    if (ImGui::Checkbox("Draw depth first, then shade", &enabled)) m_renderer->SetDepthPrepass(enabled);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Turn off to compare GPU times; the image stays the same.\n"
                          "Not saved: Project Settings > Rendering decides for the project and the game.");
}

void PerformancePanel::DrawCulling() const {
    if (!m_renderer) return;

    ImGui::Spacing();
    ImGui::SeparatorText("Frustum culling");

    // Not saved: the renderer starts every run with culling on
    bool enabled = m_renderer->IsFrustumCullingEnabled();
    if (ImGui::Checkbox("Cull meshes outside the camera", &enabled)) m_renderer->SetFrustumCulling(enabled);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Turn off to compare GPU times. Not saved: culling is on again next run.");

    CullingStats stats;
    if (!m_renderer->GetCullingStats(&stats)) {
        ImGui::TextDisabled("No culling counts yet");
        return;
    }
    ImGui::TextUnformatted(CullingSummary::Text(stats, enabled).c_str());
    ImGui::TextDisabled("Last frame, all views");
}