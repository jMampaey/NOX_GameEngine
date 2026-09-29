#pragma once

#include <imgui.h>

#include "play_controller.hpp"

// ── play_toolbar.hpp ───────────────────────────────────────────────────────
// The Play / Pause / Step / Stop row shown at the top of both the Scene and
// the Game view, so docked side by side their images line up. Both toolbars
// drive the same PlayController, so they always show the same state.
//
// Call right after ImGui::Begin in a window with zero padding (the view image
// fills it edge to edge), before the letterboxed image.

namespace PlayToolbar {

    inline void Draw(PlayController* play) {
        // No controller: still reserve the row, so both views keep the same layout
        const float top = ImGui::GetCursorPosY();

        // The window has no padding, so the toolbar adds its own
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 6.f, top + 4.f));

        if (!play) {
            ImGui::Dummy(ImVec2(0.f, ImGui::GetFrameHeight()));
        } else {
            switch (play->Current()) {
                case PlayController::Mode::Edit:
                    if (ImGui::Button("Play")) play->Play();
                    break;

                case PlayController::Mode::Play:
                    if (ImGui::Button("Pause")) play->Pause();
                    ImGui::SameLine();
                    if (ImGui::Button("Stop")) play->Stop();
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.f, 0.6f, 0.15f, 1.f), "PLAYING - changes are discarded on Stop");
                    break;

                case PlayController::Mode::Paused:
                    if (ImGui::Button("Resume")) play->Resume();
                    ImGui::SameLine();
                    if (ImGui::Button("Step")) play->StepOnce();
                    ImGui::SameLine();
                    if (ImGui::Button("Stop")) play->Stop();
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.f, 1.f), "PAUSED - changes are discarded on Stop");
                    break;
            }
        }

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.f);
    }

} // namespace PlayToolbar