#include "game_view_panel.hpp"

#include "camera_math.hpp"
#include "panel_utils.hpp"
#include "play_toolbar.hpp"
#include "view_mode_combo.hpp"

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
    m_renderer->SetViewMode(viewMode); // this view's own (BeginView reset it to Lit)
    return true;
}

// ── Game input focus ───────────────────────────────────────────────────────

bool GameViewPanel::EditorWantsEscape() {
    if (!ImGui::GetCurrentContext()) return false;
    const ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_NoKeyboard) return true; // a press-to-bind is listening
    if (io.WantTextInput) return true;                               // a text field is being edited
    return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); // popups, modals
}

void GameViewPanel::UpdateInputFocus() {
    const bool windowActive = MouseCapture::HasFocus(m_hwnd);

    // Escape stops Play mode (Phase 29). Read from the platform as an edge,
    // like Shift+F1 — ImGui has no keyboard while the game has focus. Only
    // while the editor is the active window: the platform polls the OS.
    const bool escapeDown    = m_platform && windowActive && m_platform->IsKeyDown(KeyCode::Escape);
    const bool escapePressed = escapeDown && !m_escapeHeld;
    m_escapeHeld             = escapeDown;
    if (escapePressed && IsPlaying() && (m_focused || !EditorWantsEscape())) {
        ReleaseInputFocus(); // cursor and ImGui input back before the scene is restored
        m_focusRequested = false;
        m_play->Stop();
        return;
    }

    // Shift+F1, as an edge: read from the platform, ImGui has no keyboard
    // while the game has focus
    const bool releaseDown = m_platform && m_platform->IsKeyDown(KeyCode::F1) && m_platform->IsKeyDown(KeyCode::Shift);
    const bool releasePressed = releaseDown && !m_releaseHeld;
    m_releaseHeld             = releaseDown;

    const bool canHaveFocus = IsPlaying() && IsOpen() && m_visible && windowActive;
    if (!canHaveFocus || (m_focused && releasePressed)) {
        ReleaseInputFocus();
        m_focusRequested = false;
        return;
    }

    if (m_focusRequested && !m_focused) TakeInputFocus();
    m_focusRequested = false;

    // Keep the hidden cursor where it was locked. The game's Look comes from
    // raw mouse input (engine.input), so the delta here is not needed.
    if (m_focused) {
        float dx = 0.f, dy = 0.f;
        m_capture.ConsumeDelta(dx, dy);
    }
}

void GameViewPanel::TakeInputFocus() {
    if (m_focused || !m_hwnd) return;
    m_capture.Begin(m_hwnd);
    m_focused = true;

    // ImGui sees nothing while the game has focus: no hover, no clicks, no
    // shortcuts (Ctrl+S, W / E / R gizmo modes, Delete...)
    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (!(io.ConfigFlags & (ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard))) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
            m_setImGuiFlags = true;
        }
    }
}

void GameViewPanel::ReleaseInputFocus() {
    if (!m_focused) return;
    m_focused = false;
    m_capture.End();

    if (m_setImGuiFlags && ImGui::GetCurrentContext())
        ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard);
    m_setImGuiFlags = false;
}

// ── Draw ───────────────────────────────────────────────────────────────────

void GameViewPanel::Draw() {
    // Pressing Play brings the Game view to the front (once, on the
    // transition) and gives it input focus
    const bool editing = !m_play || m_play->IsEditing();
    if (m_wasEditing && !editing) {
        ImGui::SetNextWindowFocus();
        m_focusRequested = true;
    }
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
    // with the Game view's own view mode and "Debug" toggle on the right
    const char* debugLabel = "Debug";
    const float debugWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                             ImGui::CalcTextSize(debugLabel).x;
    const float trailingWidth = ViewModeCombo::Width() + ImGui::GetStyle().ItemSpacing.x + debugWidth;
    PlayToolbar::Draw(
        m_play,
        [&] {
            ViewModeCombo::Draw("##GameViewMode", &viewMode);
            ImGui::SameLine();
            ImGui::BeginDisabled(!m_debugDraw);
            ImGui::Checkbox(debugLabel, &showDebugDraw);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Show debug rendering (physics, shapes, labels) in the Game view.\n"
                                  "The Debug menu picks which categories are drawn.");
        },
        trailingWidth);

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
        // first visible frame the image may be a frame old — not noticeable.
        // With "Debug" on, the debug shapes and labels are already in it
        const bool drawn = m_srvValid && m_srvGpu.ptr != 0;
        if (drawn) ImGui::Image(m_srvGpu.ptr, rect.size);

        // Click the image while playing: the game gets input again
        if (drawn && IsPlaying() && !m_focused && ImGui::IsItemClicked(ImGuiMouseButton_Left))
            m_focusRequested = true;

        if (drawn && IsPlaying()) {
            const ImVec2 min    = ImGui::GetItemRectMin();
            const ImVec2 max    = ImGui::GetItemRectMax();
            const bool   paused = m_play->Current() == PlayController::Mode::Paused;
            const ImU32  color  = paused ? IM_COL32(90, 160, 255, 255) : IM_COL32(255, 150, 40, 255);
            ImDrawList*  draw   = ImGui::GetWindowDrawList();
            draw->AddRect(min, max, color, 0.f, 0, 3.f);

            // Where input goes, in the image's top-left corner
            const char*  hint    = m_focused ? "Shift+F1 to release the mouse - Esc to stop"
                                             : "Click to give the game input - Esc to stop";
            const ImVec2 padding = ImVec2(8.f, 6.f);
            const ImVec2 textPos = ImVec2(min.x + 10.f, min.y + 10.f);
            const ImVec2 text    = ImGui::CalcTextSize(hint);
            draw->AddRectFilled(ImVec2(textPos.x - padding.x, textPos.y - padding.y),
                                ImVec2(textPos.x + text.x + padding.x, textPos.y + text.y + padding.y),
                                IM_COL32(0, 0, 0, 160), 4.f);
            draw->AddText(textPos, m_focused ? IM_COL32(200, 200, 200, 255) : IM_COL32(255, 255, 255, 255), hint);
        }
    }

    ImGui::End();
}