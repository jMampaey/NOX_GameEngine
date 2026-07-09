#pragma once

// ── i_panel.hpp ────────────────────────────────────────────────────────────
//
// Base interface for all editor panels. Each panel is responsible for
// opening and closing its own ImGui window inside Draw()
//
// EditorUI holds a flat list if IPanel* and calls Draw() on each overy frame
// after the dockspace is set up. Panels never call ImGui::NewFrame/Render

struct IPanel {
    virtual ~IPanel() = default;

    // Called once per frame between ImGui::NewFrame and ImGui::Render
    // The panel opens its own ImGui::Begin/End block
    virtual void Draw() = 0;
};