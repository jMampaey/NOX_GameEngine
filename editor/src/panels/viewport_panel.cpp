#include "viewport_panel.hpp"

void ViewportPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Viewport");

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) ImGui::Image(m_offscreenSrv.ptr, size);

    // Track hover state for camera activation
    m_hovered = ImGui::IsWindowHovered();

    ImGui::End();
    ImGui::PopStyleVar();
}

void ViewportPanel::Update(const float deltaTime) {
    if (!m_platform || !m_renderer) return;

    // Camera is only active when viewport is hovered AND right-click is held
    const bool active = m_hovered && m_platform->IsMouseButtonDown(MouseButton::Right);
    camera.Update(m_platform, deltaTime, active);

    // Push camera matrices to renderer before any DrawMesh calls this frame
    const float aspect = m_lastSize.y > 0.f ? m_lastSize.x / m_lastSize.y : 1.f;
    m_renderer->SetCamera(camera.GetViewMatrix(), camera.GetProjMatrix(aspect));
}
