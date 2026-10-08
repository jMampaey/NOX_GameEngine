#pragma once

#include "editor_panel.hpp"
#include "settings.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

// ── SettingsWindow (Phase 21, Step 4) ──────────────────────────────────────
// Edit > Preferences… (User scope) and Edit > Project Settings… (Project
// scope): a category tree on the left, the selected category's settings on
// the right, drawn with ReflectedFieldUI like the Inspector.
//
// Edits go straight into the live SettingsRegistry values, so they apply
// immediately (EditorUI copies them into the editor every frame). A value a
// type's Validate rejects is not applied; the message stays under it until
// the next accepted edit. Not undo steps (Decision D).
//
// Saving is the owner's business: user settings autosave; project settings
// show a '*' and save with the Save button or Ctrl+S (callbacks below).
// Types whose fields are all Hidden (editor state) never appear.
//
// Custom pages (Phase 28): a type can get a hand-written page instead of its
// reflected fields (settings.Project.Input: the bindings editor). The drawer
// edits a copy of the value and returns true when it changed it; the copy
// then goes through Validate like any field edit.

class SettingsWindow : public EditorPanel {
public:
    SettingsWindow(const char* title, SettingsScope scope) : EditorPanel(title), m_scope(scope) {}

    void SetSettings(SettingsRegistry* settings) { m_settings = settings; }

    // Optional: project settings. With onSave set, the window shows Save /
    // Revert and a '*' while isDirty() is true.
    std::function<bool()> isDirty;
    std::function<void()> onSave;
    std::function<void()> onRevert;

    // Optional buttons in the window's footer for things that aren't a
    // reflected setting (Preferences: "Reset Layout"). With a confirmation
    // text, the button asks first.
    struct FooterAction {
        const char*           label;
        const char*           tooltip;
        const char*           confirmation; // nullptr: run right away
        std::function<void()> run;
    };
    std::vector<FooterAction> footerActions;

    // A hand-written page for the settings type with this name (e.g.
    // "settings.Project.Input"). value points to a copy of the type's value.
    using CustomDrawer = std::function<bool(void* value)>;
    void SetCustomDrawer(const char* typeName, CustomDrawer drawer) {
        m_customDrawers.emplace_back(typeName, std::move(drawer));
    }

    // Opens the window, or brings it to the front if it is already open
    // (behind other windows, or a hidden tab after docking it)
    void Open() {
        SetOpen(true);
        m_focusNext = true;
    }

    void Draw() override;

    // Category paths ("Editor/Camera") of the visible types, sorted; parents
    // come before children. Public for tests.
    [[nodiscard]] std::vector<std::string> Categories() const;

private:
    void DrawTree(const std::vector<std::string>& categories);
    void DrawCategory(const std::string& category);
    void DrawFooterActions();
    [[nodiscard]] bool IsVisible(const SettingsEntry& entry) const;
    [[nodiscard]] const CustomDrawer* FindCustomDrawer(const char* typeName) const;

    SettingsRegistry* m_settings = nullptr;
    SettingsScope     m_scope;
    std::string       m_selected;
    std::string       m_rejectedType;    // the type whose last edit was refused
    std::string       m_rejectedMessage;
    std::vector<unsigned char> m_scratch;
    bool                       m_focusNext = false;
    int                        m_confirming = -1; // footerActions index waiting for its confirmation
    std::vector<std::pair<std::string, CustomDrawer>> m_customDrawers;
};