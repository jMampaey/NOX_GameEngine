#include "viewport_panel.hpp"

void ViewportPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Viewport");
    ImGui::PopStyleVar(); // only the window itself needs zero padding

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) ImGui::Image(m_offscreenSrv.ptr, size);

    // Track hover state for camera activation
    m_hovered = ImGui::IsWindowHovered();

    ImGui::End();
}

void ViewportPanel::Update(const float deltaTime) {
    if (!m_platform || !m_renderer) return;

    const bool rmbDown = m_platform->IsMouseButtonDown(MouseButton::Right);
    const bool active  = m_hovered && rmbDown;

    // ── Mouse delta for camera look ────────────────────────────────────────
    // Read absolute screen position and compute per-frame delta here so the
    // camera never touches raw coordinates.
    // Zero the delta on the FIRST active frame (RMB just pressed or viewport
    // just hovered) to prevent the camera from jumping from wherever the
    // cursor was before activation. A small drag threshold also filters out
    // the natural hand jitter that occurs the moment the button is pressed.
    const auto [mouseX, mouseY] = m_platform->GetMousePosition();

    float dx = 0.f, dy = 0.f;
    if (active && m_cameraWasActive) {
        dx = static_cast<float>(mouseX - m_lastMouseX);
        dy = static_cast<float>(mouseY - m_lastMouseY);

        // Dead-zone: ignore sub-pixel jitter (1 px at typical sensitivity ≈ 0.2°)
        constexpr float kDeadZone = 1.5f;
        if (dx > -kDeadZone && dx < kDeadZone) dx = 0.f;
        if (dy > -kDeadZone && dy < kDeadZone) dy = 0.f;
    }

    m_lastMouseX      = mouseX;
    m_lastMouseY      = mouseY;
    m_cameraWasActive = active;

    camera.Update(m_platform, deltaTime, active, dx, dy);

    // Push camera matrices to renderer before any DrawMesh calls this frame
    const float aspect = m_lastSize.y > 0.f ? m_lastSize.x / m_lastSize.y : 1.f;
    m_renderer->SetCamera(camera.GetViewMatrix(), camera.GetProjMatrix(aspect));
}