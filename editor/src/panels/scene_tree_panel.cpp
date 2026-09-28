#include "scene_tree_panel.hpp"
#include "scene_edit.hpp"
#include "log.hpp"

#include <imgui.h>
#include <cstdio>
#include <vector>

void SceneTreePanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    if (!m_scene) {
        ImGui::TextDisabled("No scene loaded");
        ImGui::End();
        return;
    }

    // Sized from the scene itself — no fixed cap on the number of roots
    std::vector<EntityID> roots(m_scene->GetAllEntities(nullptr, 0));
    roots.resize(roots.empty() ? 0 : m_scene->GetRootEntities(roots.data(), static_cast<uint32_t>(roots.size())));

    for (const EntityID root : roots) DrawEntityNode(root);

    if (roots.empty()) ImGui::TextDisabled(CanEdit() ? "Empty scene - right-click to create an entity" : "Empty scene");

    // Click on empty space: deselect. Right-click on empty space: create a root.
    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered())
        SetSelected(INVALID_ENTITY);

    if (ImGui::BeginPopupContextWindow("tree_background", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        ImGui::BeginDisabled(!CanEdit());
        if (ImGui::MenuItem("Create Empty")) {
            m_pendingAction = Action::CreateRoot;
            m_pendingTarget = INVALID_ENTITY;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    HandleShortcuts();

    ImGui::End();

    ApplyPendingAction();
}

void SceneTreePanel::DrawEntityNode(const EntityID entity) {
    char name[64] = {};
    m_scene->GetEntityName(entity, name, sizeof(name));

    uint32_t childCount = 0;
    m_scene->GetChildren(entity, nullptr, 0, &childCount);
    std::vector<EntityID> children(childCount);
    if (childCount > 0) m_scene->GetChildren(entity, children.data(), childCount, &childCount);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;

    if (childCount == 0) flags |= ImGuiTreeNodeFlags_Leaf;
    if (m_selected == entity) flags |= ImGuiTreeNodeFlags_Selected;

    const bool renaming = m_renaming == entity;
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "%s",
                                        renaming ? "" : name);

    if (ImGui::IsItemClicked() && !renaming) m_selected = entity;

    // Right-click selects the entity too, then opens its menu
    if (ImGui::BeginPopupContextItem()) {
        m_selected = entity;
        DrawContextMenu(entity);
        ImGui::EndPopup();
    }

    if (renaming) {
        ImGui::SameLine();
        DrawRenameField(entity);
    }

    if (open) {
        for (const EntityID child : children) DrawEntityNode(child);
        ImGui::TreePop();
    }
}

void SceneTreePanel::DrawRenameField(const EntityID entity) {
    if (m_renameFocusNeeded) {
        ImGui::SetKeyboardFocusHere();
        m_renameFocusNeeded = false;
    }

    ImGui::SetNextItemWidth(-1.f);
    const bool committed = ImGui::InputText("##rename", m_renameBuffer, sizeof(m_renameBuffer),
                                            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

    if (committed) {
        if (m_renameBuffer[0] != '\0') {
            m_scene->SetEntityName(entity, m_renameBuffer);
            MarkDirty();
        }
        m_renaming = INVALID_ENTITY;
    } else if (ImGui::IsItemDeactivated()) {
        // Escape, or clicked elsewhere: keep the old name
        m_renaming = INVALID_ENTITY;
    }
}

bool SceneTreePanel::DrawContextMenu(const EntityID entity) {
    bool chosen = false;
    auto item = [&](const char* label, const char* shortcut, const Action action) {
        if (ImGui::MenuItem(label, shortcut)) {
            m_pendingAction = action;
            m_pendingTarget = entity;
            chosen          = true;
        }
    };

    ImGui::BeginDisabled(!CanEdit());
    item("Create Child", nullptr, Action::CreateChild);
    ImGui::Separator();
    item("Rename", "F2", Action::Rename);
    item("Duplicate", "Ctrl+D", Action::Duplicate);
    ImGui::Separator();
    item("Delete", "Del", Action::Delete);
    ImGui::EndDisabled();

    if (!CanEdit()) ImGui::TextDisabled("Stop playing to edit the scene");
    return chosen;
}

void SceneTreePanel::HandleShortcuts() {
    if (!CanEdit() || m_selected == INVALID_ENTITY || m_renaming != INVALID_ENTITY) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::GetIO().WantTextInput) return;

    const bool ctrl = ImGui::GetIO().KeyCtrl;
    Action action = Action::None;
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false))                     action = Action::Rename;
    else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false))        action = Action::Duplicate;
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))           action = Action::Delete;

    if (action != Action::None) {
        m_pendingAction = action;
        m_pendingTarget = m_selected;
    }
}

void SceneTreePanel::ApplyPendingAction() {
    const Action   action = m_pendingAction;
    const EntityID target = m_pendingTarget;
    m_pendingAction = Action::None;
    m_pendingTarget = INVALID_ENTITY;

    if (action == Action::None || !CanEdit()) return;

    switch (action) {
        case Action::None:
            break;

        case Action::CreateRoot:
        case Action::CreateChild: {
            const EntityID parent  = action == Action::CreateChild ? target : INVALID_ENTITY;
            const EntityID created = SceneEdit::CreateEntity(m_scene, "Entity", parent);
            m_selected = created;
            // Start typing a name straight away
            m_renaming          = created;
            m_renameFocusNeeded = true;
            snprintf(m_renameBuffer, sizeof(m_renameBuffer), "Entity");
            MarkDirty();
            break;
        }

        case Action::Rename:
            m_renaming          = target;
            m_renameFocusNeeded = true;
            m_scene->GetEntityName(target, m_renameBuffer, sizeof(m_renameBuffer));
            break;

        case Action::Duplicate:
            if (const EntityID copy = SceneEdit::Duplicate(m_scene, m_materials, target); copy != INVALID_ENTITY) {
                m_selected = copy;
                MarkDirty();
            }
            break;

        case Action::Delete: {
            // Clear the selection if it was inside the deleted subtree
            if (SceneEdit::IsInSubtree(m_scene, target, m_selected)) m_selected = INVALID_ENTITY;
            if (SceneEdit::IsInSubtree(m_scene, target, m_renaming)) m_renaming = INVALID_ENTITY;
            char name[64];
            m_scene->GetEntityName(target, name, sizeof(name));
            if (const uint32_t deleted = SceneEdit::DeleteSubtree(m_scene, target); deleted > 0) {
                Log::Info("Scene: deleted '{}' ({} entities)", name, deleted);
                MarkDirty();
            }
            break;
        }
    }
}
