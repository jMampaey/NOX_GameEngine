#include "viewport_panel.hpp"

void ViewportPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Viewport");

    ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 1.f) size.x = 1.f;
    if (size.y < 1.f) size.y = 1.f;

    // Cache the size so main.cpp can call GetSize() next frame and resize the
    // offscreen target before BeginOffscreen() records any commands against it.
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) ImGui::Image(static_cast<ImTextureID>(m_offscreenSrv.ptr), size);

    ImGui::End();
    ImGui::PopStyleVar();
}
