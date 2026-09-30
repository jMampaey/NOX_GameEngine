#include "game_view_panel.hpp"

#include "camera_math.hpp"
#include "panel_utils.hpp"
#include "play_toolbar.hpp"

#include <cstdint>

void GameViewPanel::ResizeView() {
    if (!m_renderer || m_view == INVALID_VIEW) return;
    if (!IsOpen()) return; // closed: keep the last size, nothing to show

    const auto width  = static_cast<uint32_t>(m_lastSize.x);
    const auto height = static_cast<uint32_t>(m_lastSize.y);

    // Copy the SRV only when the target changed: ResizeView recreates it
    if (m_renderer->ViewNeedsResize(m_view, width, height) || !m_srvValid) {
        if (m_renderer->ResizeView(m_view, width, height)) {
            m_renderer->CopyViewSRVTo(m_view, &m_srvCpu);
            m_srvValid = true;
        }
    }
}

bool GameViewPanel::WantsRender() const {
    return m_view != INVALID_VIEW && m_srvValid && IsOpen() && m_visible && m_scene &&
           m_scene->GetPrimaryCamera() != INVALID_ENTITY;
}

bool GameViewPanel::GetCameraMatrices(mat4* outView, mat4* outProj) const {
    if (!m_scene) return false;

    const EntityID camera = m_scene->GetPrimaryCamera();
    CameraDesc     desc;
    if (camera == INVALID_ENTITY || !m_scene->GetCamera(camera, &desc)) return false;

    mat4 world;
    m_scene->GetWorldTransform(camera, &world);

    const float aspect = m_lastSize.y > 0.f ? m_lastSize.x / m_lastSize.y : 1.f;
    if (outView) *outView = CameraMath::ViewFromWorld(world);
    if (outProj) *outProj = CameraMath::Projection(desc, aspect);
    return true;
}

bool GameViewPanel::ApplyCamera() const {
    mat4 view, proj;
    if (!m_renderer || !GetCameraMatrices(&view, &proj)) return false;
    m_renderer->SetCamera(view, proj);
    return true;
}

void GameViewPanel::Draw() {
    // Pressing Play brings the Game view to the front (once, on the transition)
    const bool editing = !m_play || m_play->IsEditing();
    if (m_wasEditing && !editing) ImGui::SetNextWindowFocus();
    m_wasEditing = editing;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool visible = ImGui::Begin(GetName(), OpenFlag());
    ImGui::PopStyleVar();

    m_visible = visible && IsOpen();
    if (!visible) {
        ImGui::End();
        return;
    }

    // Same toolbar as the Scene view, so docked side by side the images line up,
    // with the Game view's own "Debug" toggle on the right
    const char* debugLabel = "Debug";
    const float debugWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                             ImGui::CalcTextSize(debugLabel).x;
    PlayToolbar::Draw(
        m_play,
        [&] {
            ImGui::BeginDisabled(!m_debugDraw);
            ImGui::Checkbox(debugLabel, &showDebugDraw);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Show debug rendering (physics, shapes, labels) in the Game view.\n"
                                  "The Debug menu picks which categories are drawn.");
        },
        debugWidth);

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;

    const bool hasCamera = m_scene && m_scene->GetPrimaryCamera() != INVALID_ENTITY;

    if (!hasCamera) {
        // Centred hint instead of a stale or black image
        const char*  line1 = "No camera in scene";
        const char*  line2 = "Add a Camera to an entity in the Inspector and mark it Primary";
        const ImVec2 origin = ImGui::GetCursorPos();
        const ImVec2 s1     = ImGui::CalcTextSize(line1);
        const ImVec2 s2     = ImGui::CalcTextSize(line2);
        const float  top    = origin.y + (size.y - s1.y - s2.y - ImGui::GetStyle().ItemSpacing.y) * 0.5f;

        ImGui::SetCursorPos(ImVec2(origin.x + (size.x - s1.x) * 0.5f, top));
        ImGui::TextUnformatted(line1);
        ImGui::SetCursorPosX(origin.x + (size.x - s2.x) * 0.5f);
        ImGui::TextDisabled("%s", line2);
    } else {
        // Fixed aspect ratio, same as the Scene view: black bars fill the rest,
        // and the render target / camera aspect use only the image's size
        const PanelUtils::ViewRect rect = PanelUtils::BeginLetterbox();
        m_lastSize = rect.size;

        // Rendered this frame only if it was visible last frame; on the very
        // first visible frame the image may be a frame old — not noticeable
        const bool drawn = m_srvValid && m_srvGpu.ptr != 0;
        if (drawn) ImGui::Image(m_srvGpu.ptr, rect.size);

        // Debug labels, projected with the game camera
        if (drawn && WantsDebugDraw()) {
            mat4 view, proj;
            if (GetCameraMatrices(&view, &proj))
                PanelUtils::DrawDebugLabels(m_debugDraw, view, proj, ImGui::GetItemRectMin(), rect.size);
        }

        if (drawn && m_play && !m_play->IsEditing()) {
            const bool  paused = m_play->Current() == PlayController::Mode::Paused;
            const ImU32 color  = paused ? IM_COL32(90, 160, 255, 255) : IM_COL32(255, 150, 40, 255);
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), color, 0.f, 0,
                                                3.f);
        }
    }

    ImGui::End();
}