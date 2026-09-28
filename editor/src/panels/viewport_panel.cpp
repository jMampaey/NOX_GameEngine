#include "viewport_panel.hpp"
#include "math.hpp"

void ViewportPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool visible = ImGui::Begin(GetName(), OpenFlag());
    ImGui::PopStyleVar(); // only the window itself needs zero padding

    if (!visible) {
        // Collapsed or a hidden tab — can't be hovered
        m_hovered = false;
        ImGui::End();
        return;
    }

    DrawPlayToolbar();

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) {
        ImGui::Image(m_offscreenSrv.ptr, size);
        const ImVec2 imageMin = ImGui::GetItemRectMin();
        const ImVec2 imageMax = ImGui::GetItemRectMax();
        DrawDebugLabels(imageMin, size);

        // While playing or paused: a border that can't be missed
        if (m_play && !m_play->IsEditing()) {
            const bool  paused = m_play->Current() == PlayController::Mode::Paused;
            const ImU32 color  = paused ? IM_COL32(90, 160, 255, 255) : IM_COL32(255, 150, 40, 255);
            ImGui::GetWindowDrawList()->AddRect(imageMin, imageMax, color, 0.f, 0, 3.f);
        }
    }

    // Track hover state for camera activation
    m_hovered = ImGui::IsWindowHovered();

    ImGui::End();

    // Closed with the window's X this frame: the mouse was over the window,
    // so don't leave a stale hover behind for when it is reopened
    if (!IsOpen()) m_hovered = false;
}

void ViewportPanel::Update(const float deltaTime) {
    if (!m_platform || !m_renderer) return;

    const bool rmbDown = m_platform->IsMouseButtonDown(MouseButton::Right);
    const bool active  = IsOpen() && m_hovered && rmbDown;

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

void ViewportPanel::DrawDebugLabels(const ImVec2& imageMin, const ImVec2& imageSize) const {
    if (!m_debugDraw || imageSize.x < 1.f || imageSize.y < 1.f) return;

    uint32_t count = 0;
    const DebugLabel* labels = m_debugDraw->GetLabels(&count);
    if (!labels || count == 0) return;

    // Same view/projection the renderer received in Update()
    const float aspect  = imageSize.x / imageSize.y;
    const mat4  viewProj = Math::MatMul(camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (uint32_t i = 0; i < count; ++i) {
        const DebugLabel& label = labels[i];
        const vec3&       p     = label.position;
        const mat4&       m     = viewProj;

        // Row-vector projection, matching mul(float4(p, 1), VP) in the shaders
        const float cx = p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0];
        const float cy = p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1];
        const float cz = p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2];
        const float cw = p.x * m.m[0][3] + p.y * m.m[1][3] + p.z * m.m[2][3] + m.m[3][3];
        if (cw <= 1e-4f) continue; // behind the camera

        const float nx = cx / cw, ny = cy / cw, nz = cz / cw;
        if (nx < -1.f || nx > 1.f || ny < -1.f || ny > 1.f || nz < 0.f || nz > 1.f) continue;

        const ImVec2 textSize = ImGui::CalcTextSize(label.text);
        const ImVec2 pos = {
            imageMin.x + (nx * 0.5f + 0.5f) * imageSize.x - textSize.x * 0.5f, // centred horizontally
            imageMin.y + (0.5f - ny * 0.5f) * imageSize.y - textSize.y * 0.5f,
        };

        const ImU32 color = ImGui::ColorConvertFloat4ToU32({label.color.x, label.color.y, label.color.z, 1.f});
        drawList->AddText({pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 200), label.text); // drop shadow
        drawList->AddText(pos, color, label.text);
    }
}

void ViewportPanel::DrawPlayToolbar() const {
    if (!m_play) return;

    // The window has no padding (the image fills it edge to edge), so the
    // toolbar adds its own
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 6.f, ImGui::GetCursorPosY() + 4.f));

    switch (m_play->Current()) {
        case PlayController::Mode::Edit:
            if (ImGui::Button("Play")) m_play->Play();
            break;

        case PlayController::Mode::Play:
            if (ImGui::Button("Pause")) m_play->Pause();
            ImGui::SameLine();
            if (ImGui::Button("Stop")) m_play->Stop();
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.f, 0.6f, 0.15f, 1.f), "PLAYING - changes are discarded on Stop");
            break;

        case PlayController::Mode::Paused:
            if (ImGui::Button("Resume")) m_play->Resume();
            ImGui::SameLine();
            if (ImGui::Button("Step")) m_play->StepOnce();
            ImGui::SameLine();
            if (ImGui::Button("Stop")) m_play->Stop();
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.f, 1.f), "PAUSED - changes are discarded on Stop");
            break;
    }

    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.f);
}
