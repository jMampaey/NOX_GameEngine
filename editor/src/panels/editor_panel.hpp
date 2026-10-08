#pragma once

// ── i_panel.hpp ────────────────────────────────────────────────────────────
//
// Base class for all editor panels. Holds the two pieces of state every panel
// shares: its window name and whether it is open.
//
// EditorUI holds a flat list of IPanel* and, every frame after the dockspace
// is set up:
//   - calls Tick() on every panel, open or closed
//   - calls Draw() only on open panels
// The Window menu is built from the same list, binding each item to the
// panel's open flag. Panels never call ImGui::NewFrame/Render.

class EditorPanel {
public:
    // name must be a string literal (or otherwise outlive the panel) — it is
    // stored as a pointer and doubles as the ImGui window name, so it must be
    // unique across panels.
    explicit EditorPanel(const char* name, const bool openByDefault = true)
        : m_name(name), m_open(openByDefault) {}

    virtual ~EditorPanel() = default;

    [[nodiscard]] const char* GetName() const { return m_name; }
    [[nodiscard]] bool IsOpen() const { return m_open; }
    void SetOpen(const bool open) { m_open = open; }

    // Pass to ImGui::Begin (adds the window's close button) and to
    // ImGui::MenuItem (checkmark + toggle). ImGui writes through the pointer.
    [[nodiscard]] bool* OpenFlag() { return &m_open; }

    // Called every frame, even while the panel is closed. For work that must
    // not stop when hidden, e.g. draining a log queue. No ImGui calls here.
    virtual void Tick() {}

    // Called once per frame between ImGui::NewFrame and ImGui::Render, only
    // while the panel is open. The panel opens its own window with
    // ImGui::Begin(GetName(), OpenFlag()) and closes it with ImGui::End().
    virtual void Draw() = 0;

private:
    const char* m_name;
    bool        m_open;
};