#include "scene_tree_panel.hpp"
#include "scene_edit.hpp"
#include "log.hpp"
#include "editor_icons.hpp"
#include "editor_theme.hpp"
#include "panel_utils.hpp"
#include "entity_drag_drop.hpp"
#include "component_registry.hpp"

#include <imgui.h>
#include <imgui_internal.h> // BeginDragDropTargetCustom: dropping a row on empty space
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace {
    // Row spacing knobs, in pixels at 100% scaling (multiplied by the DPI scale
    // when pushed). Pushed only while the tree is drawn.
    //   kFramePadY: vertical padding inside the rename field / label frame
    //   kCellPadY:  extra space above and below each row
    // Row height = font size + 2 * kFramePadY + 2 * kCellPadY
    constexpr float kFramePadY = 1.0f;
    constexpr float kCellPadY  = 1.0f;

    // Every row, real or filler, gets this height so the stripes line up.
    // Call while the compact style is pushed: frame height fits the rename field.
    float RowHeight() {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
    }

    // "<icon>  text" for a menu item, or plain text without the icon font
    std::string MenuLabel(const char* icon, const char* text) {
        return nox::editor::IconsLoaded() ? std::format("{}  {}", icon, text) : std::string(text);
    }

    // The row icon: the entity's main component's icon (EditorIcons::ForEntity)
    const char* EntityIcon(IScene* scene, const EntityID entity) {
        const ComponentRegistry* registry = scene->GetComponentRegistry();
        if (!registry) return nox::editor::EditorIcons::Entity;

        const uint32_t typeCount = scene->GetComponentTypes(entity, nullptr, 0);
        std::vector<ComponentTypeID> types(typeCount);
        if (typeCount > 0) scene->GetComponentTypes(entity, types.data(), typeCount);

        std::vector<const ComponentInfo*> infos;
        infos.reserve(types.size());
        for (const ComponentTypeID type : types) infos.push_back(registry->Find(type)); // null mid-reload: skipped
        return nox::editor::EditorIcons::ForEntity(infos.data(), static_cast<uint32_t>(infos.size()));
    }
}

void SceneTreePanel::Tick() {
    // Undo of a create, Delete, a scene replaced: deleted entities leave the
    // selection before any panel reads it this frame
    if (m_selection.Prune(m_scene) && m_renaming != INVALID_ENTITY && m_scene &&
        m_scene->GetEntityUUID(m_renaming) == INVALID_ENTITY_UUID)
        m_renaming = INVALID_ENTITY;
}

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

    m_drawnRows.clear();

    // One-column table: RowBg gives every row an alternating background
    // (TableRowBg / TableRowBgAlt from the theme). Each node is one row;
    // tree indentation still works inside the column. Empty filler rows
    // continue the stripes down to the bottom of the panel.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float       dpi   = nox::editor::GetDpiScale();
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(style.CellPadding.x, kCellPadY * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x, kFramePadY * dpi));
    if (ImGui::BeginTable("##scene_tree", 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoPadOuterX)) {
        const float rowHeight = RowHeight();

        for (const EntityID root : roots) DrawEntityNode(root);

        if (roots.empty()) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled(CanEdit() ? "Empty scene - right-click to create an entity" : "Empty scene");
        }

        // Filler rows are not items: clicks on them still count as empty space
        // (deselect / background context menu). floor() so they never add a
        // scrollbar on their own; with a long scene this is simply 0.
        const int fillerRows = static_cast<int>(ImGui::GetContentRegionAvail().y / rowHeight);
        for (int i = 0; i < fillerRows; ++i) ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);

        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);

    // The rows Shift+click ranges over next frame
    m_visibleRows.swap(m_drawnRows);

    // A row dropped on empty space: make it a root. The whole window is the
    // target; a row is smaller, so a drop on a row goes to the row instead
    if (CanEdit()) {
        const ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (ImGui::BeginDragDropTargetCustom(window->InnerRect, ImGui::GetID("##tree_root_drop"))) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEntityPayloadType);
                payload && payload->DataSize == sizeof(EntityDragPayload)) {
                EntityDragPayload dragged;
                std::memcpy(&dragged, payload->Data, sizeof(dragged));
                QueueReparent(dragged.uuid, INVALID_ENTITY);
            }
            ImGui::EndDragDropTarget();
        }
    }

    // Click on empty space: deselect (kept while Ctrl / Shift is held).
    // Right-click on empty space: create a root.
    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered()) {
        const ImGuiIO& io = ImGui::GetIO();
        if (!io.KeyCtrl && !io.KeyShift) SetSelected(INVALID_ENTITY);
    }

    if (ImGui::BeginPopupContextWindow("tree_background", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        ImGui::BeginDisabled(!CanEdit());
        if (ImGui::MenuItem(MenuLabel(nox::editor::EditorIcons::Add, "Create Empty").c_str())) {
            m_pendingAction = Action::CreateRoot;
            m_pendingTarget = INVALID_ENTITY;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    HandleShortcuts();

    // One attempt per selection: if the row wasn't drawn (deleted entity,
    // collapsed window), don't keep trying every frame
    m_revealSelected = false;

    ImGui::End();

    ApplyPendingAction();
}

void SceneTreePanel::DrawEntityNode(const EntityID entity) {
    ImGui::TableNextRow(ImGuiTableRowFlags_None, RowHeight());
    ImGui::TableSetColumnIndex(0);
    m_drawnRows.push_back(entity);

    char name[64] = {};
    m_scene->GetEntityName(entity, name, sizeof(name));

    uint32_t childCount = 0;
    m_scene->GetChildren(entity, nullptr, 0, &childCount);
    std::vector<EntityID> children(childCount);
    if (childCount > 0) m_scene->GetChildren(entity, children.data(), childCount, &childCount);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanFullWidth; // hover/selection cover the whole row

    const EntityID primary = m_selection.Primary();
    if (childCount == 0) flags |= ImGuiTreeNodeFlags_Leaf;
    if (m_selection.Contains(entity)) flags |= ImGuiTreeNodeFlags_Selected;

    // Revealing an outside selection: open every ancestor of the primary, so
    // its row exists this frame (SetNextItemOpen also keeps them open afterwards)
    if (m_revealSelected && entity != primary && childCount > 0 &&
        SceneEdit::IsInSubtree(m_scene, entity, primary))
        ImGui::SetNextItemOpen(true);

    // Label: the main component's icon, then the name. While renaming, only
    // the icon: the rename field sits where the name was.
    const bool  renaming = m_renaming == entity;
    const char* icon     = nox::editor::IconsLoaded() ? EntityIcon(m_scene, entity) : nullptr;
    std::string label;
    if (icon) label = renaming ? std::string(icon) : std::format("{}  {}", icon, name);
    else      label = renaming ? std::string() : std::string(name);

    ImGui::AlignTextToFramePadding(); // centre the label vertically in the fixed-height row
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "%s",
                                        label.c_str());

    // ...and bring its row into view if it's scrolled away
    if (m_revealSelected && entity == primary) {
        if (!ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
        m_revealSelected = false;
    }

    // Selected when the click is released, not pressed (Phase 29): pressing
    // and dragging takes the entity to an Inspector field instead.
    // Ctrl toggles, Shift selects the range (Multi-select), a plain click
    // replaces the selection.
    //
    // Tracked by hand, not with IsItemDeactivated: ImGui's TreeNode refuses
    // a click on its label while Ctrl, Shift or Alt is held (the item never
    // activates, so it never deactivates either). The row rect still knows
    // the mouse is over it.
    //
    // A plain click, on the other hand, DOES activate the TreeNode, and a
    // plain IsWindowHovered() returns false while any item is active, so the
    // hover test must allow an active item or plain clicks never select.
    {
        const ImGuiIO& io         = ImGui::GetIO();
        const bool     rowHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                                ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (rowHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_pressedRow = entity;
        if (ImGui::IsItemToggledOpen()) m_pressedRow = INVALID_ENTITY; // the arrow opens, it doesn't select

        if (m_pressedRow == entity && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            m_pressedRow          = INVALID_ENTITY;
            const float threshold = io.MouseDragThreshold;
            const bool  dragged   = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= threshold * threshold;
            if (rowHovered && !dragged && !renaming)
                m_selection.ClickRow(entity, io.KeyCtrl, io.KeyShift, m_visibleRows);
        }
    }

    // Drag the entity onto an entity field (EntityRef) in the Inspector
    if (!renaming && ImGui::BeginDragDropSource()) {
        const EntityDragPayload payload{m_scene->GetEntityUUID(entity)};
        ImGui::SetDragDropPayload(kEntityPayloadType, &payload, sizeof(payload), ImGuiCond_Once);
        ImGui::TextUnformatted(label.c_str());
        ImGui::EndDragDropSource();
    }

    // A mesh or a material dropped from the Content Browser: assigned after the
    // tree is drawn (into a member: DrawEntityNode recurses, and the payload is ~4 KB)
    if (PanelUtils::AssetDropTarget(
            [this](const AssetDragPayload& p) {
                return CanEdit() && (AssetDragDrop::AcceptsEntity(p, nullptr) ||
                                     AssetDragDrop::AcceptsEntityMaterial(p, nullptr));
            },
            &m_dropScratch)) {
        if (AssetDragDrop::AcceptsEntity(m_dropScratch, &m_pendingMesh)) {
            m_pendingAction = Action::AssignMesh;
            m_pendingTarget = entity;
        } else if (AssetDragDrop::AcceptsEntityMaterial(m_dropScratch, &m_pendingMaterial)) {
            m_pendingAction = Action::AssignMaterial;
            m_pendingTarget = entity;
        }
    }

    // Another row dropped on this one: move it (and the selection with it)
    // under this entity (Multi-select, step 4)
    if (!renaming && CanEdit() && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEntityPayloadType);
            payload && payload->DataSize == sizeof(EntityDragPayload)) {
            EntityDragPayload dragged;
            std::memcpy(&dragged, payload->Data, sizeof(dragged));
            QueueReparent(dragged.uuid, entity);
        }
        ImGui::EndDragDropTarget();
    }

    // Right-click on a row outside the selection selects only it; on a
    // selected row the selection stays (its menu will act on all of it)
    if (ImGui::BeginPopupContextItem()) {
        if (ImGui::IsWindowAppearing() && !m_selection.Contains(entity)) m_selection.Set(entity);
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
            m_commands->RenameEntity(entity, m_renameBuffer); // an unchanged name records nothing
        }
        m_renaming = INVALID_ENTITY;
    } else if (ImGui::IsItemDeactivated()) {
        // Escape, or clicked elsewhere: keep the old name
        m_renaming = INVALID_ENTITY;
    }
}

bool SceneTreePanel::DrawContextMenu(const EntityID entity) {
    namespace EditorIcons = nox::editor::EditorIcons;
    bool chosen = false;
    auto item = [&](const char* icon, const char* label, const char* shortcut, const Action action) {
        if (ImGui::MenuItem(MenuLabel(icon, label).c_str(), shortcut)) {
            m_pendingAction = action;
            m_pendingTarget = entity;
            chosen          = true;
        }
    };

    ImGui::BeginDisabled(!CanEdit());
    item(EditorIcons::Add, "Create Child", nullptr, Action::CreateChild);
    ImGui::Separator();
    item(EditorIcons::Rename, "Rename", "F2", Action::Rename);
    item(EditorIcons::Duplicate, "Duplicate", "Ctrl+D", Action::Duplicate);
    ImGui::Separator();
    item(EditorIcons::Delete, "Delete", "Del", Action::Delete);
    ImGui::EndDisabled();

    if (!CanEdit()) ImGui::TextDisabled("Stop playing to edit the scene");
    return chosen;
}

void SceneTreePanel::HandleShortcuts() {
    if (!m_scene || m_renaming != INVALID_ENTITY) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::GetIO().WantTextInput) return;

    const bool ctrl = ImGui::GetIO().KeyCtrl;

    // Selecting works while playing too
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
        std::vector<EntityID> all(m_scene->GetAllEntities(nullptr, 0));
        all.resize(all.empty() ? 0 : m_scene->GetAllEntities(all.data(), static_cast<uint32_t>(all.size())));
        m_selection.SetAll(all);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        m_selection.Clear();
        return;
    }

    const EntityID primary = m_selection.Primary();
    if (!CanEdit() || primary == INVALID_ENTITY) return;

    Action action = Action::None;
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false))                     action = Action::Rename;
    else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false))        action = Action::Duplicate;
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))           action = Action::Delete;

    if (action != Action::None) {
        m_pendingAction = action;
        m_pendingTarget = primary;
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
            const EntityID created = m_commands->CreateEntity("Entity", parent);
            if (created == INVALID_ENTITY) break;
            m_selection.Set(created);
            // Start typing a name straight away
            m_renaming          = created;
            m_renameFocusNeeded = true;
            snprintf(m_renameBuffer, sizeof(m_renameBuffer), "Entity");
            break;
        }

        case Action::Rename:
            m_renaming          = target;
            m_renameFocusNeeded = true;
            m_scene->GetEntityName(target, m_renameBuffer, sizeof(m_renameBuffer));
            break;

        case Action::Duplicate: {
            // The copies become the selection (the last one primary)
            const std::vector<EntityID> copies = m_commands->DuplicateAll(TargetsFor(target));
            if (!copies.empty()) m_selection.SetAll(copies);
            break;
        }

        case Action::Reparent: {
            const std::vector<EntityID> moving = std::move(m_pendingMoving);
            m_pendingMoving.clear();
            if (m_commands->Reparent(moving, target) > 0) {
                // Show where they went: the new parent is opened to the primary
                if (!m_selection.IsEmpty()) m_revealSelected = true;
            }
            break;
        }

        case Action::AssignMesh:
            m_commands->SetMesh(target, m_pendingMesh); // adds nox.Mesh if the entity has none
            if (m_meshes) m_meshes->Request(m_pendingMesh);
            m_selection.Set(target);
            m_revealSelected = false; // it was just under the mouse
            break;

        case Action::AssignMaterial:
            if (m_commands->AssignMaterial(target, m_pendingMaterial)) {   // keeps the tint override
                if (m_materials) m_materials->Request(m_pendingMaterial); // loaded at the next FlushPending
                m_selection.Set(target);
                m_revealSelected = false;
            }
            break;

        case Action::Delete: {
            const std::vector<EntityID> targets = TargetsFor(target);
            for (const EntityID t : targets)
                if (SceneEdit::IsInSubtree(m_scene, t, m_renaming)) m_renaming = INVALID_ENTITY;
            char name[64];
            m_scene->GetEntityName(target, name, sizeof(name));
            if (const uint32_t deleted = m_commands->DeleteSubtrees(targets); deleted > 0) {
                if (targets.size() == 1) Log::Info("Scene: deleted '{}' ({} entities)", name, deleted);
                else Log::Info("Scene: deleted {} selected subtrees ({} entities)", targets.size(), deleted);
            }
            // Now, not at the next Tick: the Inspector draws after the tree
            m_selection.Prune(m_scene);
            break;
        }
    }
}

std::vector<EntityID> SceneTreePanel::TargetsFor(const EntityID target) const {
    // EditorCommands drops the ones under another selected entity
    if (m_selection.Contains(target)) return m_selection.Entities();
    return {target};
}

void SceneTreePanel::QueueReparent(const EntityUUID& dragged, const EntityID newParent) {
    const EntityID entity = m_scene ? m_scene->FindEntityByUUID(dragged) : INVALID_ENTITY;
    if (entity == INVALID_ENTITY || entity == newParent) return;
    m_pendingMoving = m_selection.Contains(entity) ? m_selection.Entities() : std::vector<EntityID>{entity};
    m_pendingAction = Action::Reparent;
    m_pendingTarget = newParent;
}