#pragma once

#include <string>

// ── editor_panel.hpp ───────────────────────────────────────────────────────
//
// Base class for all editor panels. Holds the two pieces of state every panel
// shares: its window name and whether it is open.
//
// EditorUI holds a flat list of EditorPanel* and, every frame after the
// dockspace is set up:
//   - calls Tick() on every panel, open or closed
//   - calls Draw() only on open panels
// The Window menu is built from the same list, binding each item to the
// panel's open flag. Panels never call ImGui::NewFrame/Render.
//
// Two names (Editor icons):
//   - GetLabel(): the plain name ("Scene Tree"). For saved state (the panel
//     open flags in imgui.ini) and anything that compares names.
//   - GetName(): the ImGui window name, with the panel's icon in front once
//     EditorUI has set an icon provider: "<icon>  Scene Tree###Scene Tree".
//     The part after "###" is the window's ID, so it never changes whether
//     the icon is there or not. Without a provider (tests, before the theme
//     loads) it is the plain name.

class EditorPanel {
public:
    // Returns the icon (UTF-8) to show in front of a panel's title, or
    // nullptr for none. Set once by EditorUI after the icon font is loaded.
    using IconProvider = const char* (*)(const char* label);

    // name must be a string literal (or otherwise outlive the panel) — it is
    // stored as a pointer, and must be unique across panels: it is the
    // window's ID.
    explicit EditorPanel(const char* name, const bool openByDefault = true)
        : m_name(name), m_open(openByDefault) {}

    virtual ~EditorPanel() = default;

    // Every panel's title gets its icon from here
    static void SetIconProvider(const IconProvider provider) { s_iconProvider = provider; }

    // The ImGui window name: pass to ImGui::Begin, DockBuilderDockWindow and
    // the Window menu. See the file comment.
    [[nodiscard]] const char* GetName() const {
        if (!s_iconProvider) return m_name;
        const char* icon = s_iconProvider(m_name);
        if (icon != m_titleIcon || m_title.empty()) { // rebuilt only when the icon changes
            m_titleIcon = icon;
            m_title     = icon ? std::string(icon) + "  " + m_name : std::string(m_name);
            m_title += "###";
            m_title += m_name;
        }
        return m_title.c_str();
    }

    // The plain name, without icon or ID suffix
    [[nodiscard]] const char* GetLabel() const { return m_name; }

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
    static inline IconProvider s_iconProvider = nullptr;

    const char*         m_name;
    bool                m_open;
    mutable std::string m_title;               // GetName()'s cache
    mutable const char* m_titleIcon = nullptr; // the icon m_title was built with
};