#pragma once

#include <imgui.h>
#include <format>
#include <functional>
#include <string>

#include "editor_icons.hpp"
#include "editor_theme.hpp"
#include "play_controller.hpp"

// ── play_toolbar.hpp ───────────────────────────────────────────────────────
// The Play / Pause / Step / Stop row shown at the top of both the Scene and
// the Game view, so docked side by side their images line up. Both toolbars
// drive the same PlayController, so they always show the same state.
//
// Call right after ImGui::Begin in a window with zero padding (the view image
// fills it edge to edge), before the letterboxed image.
//
// A view can add its own controls to the same row, right-aligned: pass them as
// `trailing` with their width (e.g. the Scene view's gizmo controls). If the
// panel is too narrow they follow the play controls instead of overlapping.
//
// Buttons are square icon buttons with the action in the tooltip (Unreal's
// toolbar); without the icon font they fall back to text buttons.

namespace PlayToolbar {

    // One toolbar button: the icon in a frame-height square, or the text
    inline bool Button(const char* icon, const char* text, const char* tooltip) {
        bool pressed = false;
        if (nox::editor::IconsLoaded()) {
            const float side = ImGui::GetFrameHeight();
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0.f, ImGui::GetStyle().FramePadding.y});
            pressed = ImGui::Button(std::format("{}##{}", icon, text).c_str(), {side, side});
            ImGui::PopStyleVar();
        } else {
            pressed = ImGui::Button(text);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
        return pressed;
    }

    inline void Draw(PlayController* play, const std::function<void()>& trailing = {}, const float trailingWidth = 0.f) {
        namespace EditorIcons = nox::editor::EditorIcons;

        // No controller: still reserve the row, so both views keep the same layout
        const float top = ImGui::GetCursorPosY();

        // The window has no padding, so the toolbar adds its own
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 6.f, top + 4.f));

        if (!play) {
            ImGui::Dummy(ImVec2(0.f, ImGui::GetFrameHeight()));
        } else {
            switch (play->Current()) {
                case PlayController::Mode::Edit:
                    if (Button(EditorIcons::Play, "Play", "Play")) play->Play();
                    break;

                case PlayController::Mode::Play:
                    if (Button(EditorIcons::Pause, "Pause", "Pause")) play->Pause();
                    ImGui::SameLine();
                    if (Button(EditorIcons::Stop, "Stop", "Stop - back to the scene as it was")) play->Stop();
                    ImGui::SameLine();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(ImVec4(1.f, 0.6f, 0.15f, 1.f), "PLAYING - changes are discarded on Stop");
                    break;

                case PlayController::Mode::Paused:
                    if (Button(EditorIcons::Play, "Resume", "Resume")) play->Resume();
                    ImGui::SameLine();
                    if (Button(EditorIcons::Step, "Step", "Step one frame")) play->StepOnce();
                    ImGui::SameLine();
                    if (Button(EditorIcons::Stop, "Stop", "Stop - back to the scene as it was")) play->Stop();
                    ImGui::SameLine();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.f, 1.f), "PAUSED - changes are discarded on Stop");
                    break;
            }
        }

        if (trailing) {
            constexpr float kRightMargin = 6.f;
            ImGui::SameLine(0.f, 16.f);
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            const float  right  = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - kRightMargin - trailingWidth;
            if (right > cursor.x) ImGui::SetCursorScreenPos(ImVec2(right, cursor.y));
            trailing();
        }

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.f);
    }

} // namespace PlayToolbar