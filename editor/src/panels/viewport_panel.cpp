#include "viewport_panel.hpp"

void ViewportPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Viewport");
    ImGui::PopStyleVar(); // pop before any content so the overlay gets normal padding

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) ImGui::Image(m_offscreenSrv.ptr, size);

    // Track hover state for camera activation
    m_hovered = ImGui::IsWindowHovered();

    // Save viewport position before closing the window so the overlay can anchor to it
    const ImVec2 vpPos = ImGui::GetWindowPos();
    ImGui::End();

    // ── Debug overlay ─────────────────────────────────────────────────────────
    // A small semi-transparent panel anchored to the top-left of the viewport.
    // Separate ImGui window so it doesn't disturb the zero-padding viewport layout.
    ImGui::SetNextWindowPos({vpPos.x + 8.f, vpPos.y + 28.f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    constexpr ImGuiWindowFlags kOverlayFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking  |
        ImGuiWindowFlags_NoNav        | ImGuiWindowFlags_NoMove     |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::Begin("##vp_debug", nullptr, kOverlayFlags);
    ImGui::Checkbox("Physics debug", &m_debugDrawPhysics);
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