#pragma once

#include "editor_panel.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "asset_drag_drop.hpp"
#include "play_controller.hpp"
#include "scene_document.hpp"
#include "editor_commands.hpp"
#include "selection.hpp"
#include "types.hpp"

#include <vector>

// ── SceneTreePanel ─────────────────────────────────────────────────────────
// Displays the scene hierarchy and owns the editor's Selection (Multi-select):
// the Scene view picks into it and the Inspector shows its primary.
//
// Selecting (Multi-select, step 2):
//   Click             only that entity
//   Ctrl+click        toggle it
//   Shift+click       the rows between the primary and it, in visible order
//   Ctrl+A            every entity            (Scene Tree focused)
//   Escape            nothing                 (Scene Tree focused)
//   Click empty space nothing (not with Ctrl / Shift held)
// Right-click on a selected row keeps the selection; on another row it
// selects only that row.
//
// Editing (Phase 14, Step 4) — right-click an entity, or the empty area:
//   Create Empty            (empty area)   a new root
//   Create Child                           a new last child of the entity
//   Rename            F2                   inline text field; Enter keeps, Escape cancels
//   Duplicate         Ctrl+D               the entity and its subtree (SceneEdit::Duplicate)
//   Delete            Del                  the entity AND its subtree
// Duplicate and Delete act on the whole selection (Multi-select, step 4) —
// its top-most entities, one undo step — unless the menu was opened on an
// unselected row. Duplicate selects the copies. Rename and Create Child stay
// single-entity.
// Reparent (Multi-select, step 4): drag a row onto another row to move it
// (with the rest of the selection, if it is selected) under that entity, or
// onto empty space to make it a root. World transforms are kept; a drop into
// its own subtree does nothing. One undo step.
// Dropping one mesh from the Content Browser onto an entity assigns it
// (adds nox.Mesh if missing) and selects the entity (Phase 18, Step 4); dropping
// one material does the same for its material, keeping the entity's tint
// override (Phase 19, Step 6).
// Shortcuts work while the Scene Tree has focus. Everything is disabled while
// playing (Stop would throw it away), and every edit marks the scene dirty.
// Edits are collected while the tree is drawn and applied afterwards, so the
// hierarchy never changes in the middle of being walked.
//
// Undo (Phase 20, Step 4): every edit goes through EditorCommands and is one
// undo step. Without commands set, the tree only shows and selects.

class SceneTreePanel : public EditorPanel {
public:
    SceneTreePanel() : EditorPanel("Scene Tree") {}

    void SetScene(IScene* scene) { m_scene = scene; }
    void SetPlayController(const PlayController* play) { m_play = play; }
    void SetSceneDocument(SceneDocument* document) { m_document = document; }
    void SetMeshRegistry(MeshRegistry* meshes) { m_meshes = meshes; } // a dropped mesh is requested
    void SetMaterialRegistry(MaterialRegistry* materials) { m_materials = materials; } // ...and a material
    void SetCommands(EditorCommands* commands) { m_commands = commands; }

    // Drops entities that no longer exist from the selection (every frame,
    // open or closed)
    void Tick() override;
    void Draw() override;

    // The shared selection. Changes made through it directly are not
    // revealed in the tree; use SetSelected / SelectAll for that.
    [[nodiscard]] Selection&       GetSelection() { return m_selection; }
    [[nodiscard]] const Selection& GetSelection() const { return m_selection; }

    // The primary: what the Inspector shows and the gizmo moves
    [[nodiscard]] EntityID GetSelected() const { return m_selection.Primary(); }
    [[nodiscard]] size_t   SelectionCount() const { return m_selection.Count(); }

    // Selection from outside the tree (picking in the Scene view, ...): only
    // this entity, or nothing. The next Draw reveals it: every ancestor is
    // expanded and the row is scrolled into view if it's off screen. Clicks
    // inside the tree don't need that.
    void SetSelected(const EntityID& entity) {
        m_selection.Set(entity);
        m_renaming       = INVALID_ENTITY;
        m_revealSelected = entity != INVALID_ENTITY;
    }

    // Several entities from outside the tree (meshes dropped into the Scene
    // view); the last one is primary and revealed
    void SelectAll(const std::vector<EntityID>& entities) {
        m_selection.SetAll(entities);
        m_renaming       = INVALID_ENTITY;
        m_revealSelected = !m_selection.IsEmpty();
    }

    // Reveals the primary on the next Draw (after a pick in the Scene view)
    void RevealPrimary() { m_revealSelected = !m_selection.IsEmpty(); }

private:
    enum class Action { None, CreateRoot, CreateChild, Rename, Duplicate, Delete, AssignMesh, AssignMaterial, Reparent };

    // What Delete / Duplicate act on: the whole selection when `target` is
    // part of it, else only `target` (a right-click on an unselected row)
    [[nodiscard]] std::vector<EntityID> TargetsFor(EntityID target) const;

    // An entity row dropped on `newParent` (INVALID_ENTITY: empty space,
    // make roots): the selection if the dragged row is in it, else that row
    void QueueReparent(const EntityUUID& dragged, EntityID newParent);

    void DrawEntityNode(EntityID entity);
    void DrawRenameField(EntityID entity);
    bool DrawContextMenu(EntityID entity); // true if an item was chosen
    void HandleShortcuts();
    void ApplyPendingAction();

    [[nodiscard]] bool CanEdit() const { return m_scene && m_commands && (!m_play || m_play->IsEditing()); }

    IScene*               m_scene     = nullptr;
    const PlayController* m_play      = nullptr;
    SceneDocument*        m_document  = nullptr;
    MeshRegistry*         m_meshes    = nullptr;
    MaterialRegistry*     m_materials = nullptr;
    EditorCommands*       m_commands  = nullptr; // every edit (EditorCommands::onChanged marks the document dirty)

    Selection m_selection;
    bool      m_revealSelected = false; // expand + scroll to the primary on the next Draw

    // Rows in the order they were drawn: this frame's (being filled) and the
    // last complete frame's, which Shift+click ranges over
    std::vector<EntityID> m_drawnRows;
    std::vector<EntityID> m_visibleRows;

    // The row the left button went down on; selected if it is released over
    // the same row without dragging (works with Ctrl / Shift held)
    EntityID m_pressedRow = INVALID_ENTITY;

    // Inline rename
    EntityID m_renaming          = INVALID_ENTITY;
    bool     m_renameFocusNeeded = false;
    char     m_renameBuffer[64]  = {};

    // Chosen while drawing, applied after the tree is drawn
    Action   m_pendingAction = Action::None;
    EntityID m_pendingTarget = INVALID_ENTITY;
    AssetID  m_pendingMesh;    // AssignMesh
    AssetID  m_pendingMaterial; // AssignMaterial
    std::vector<EntityID> m_pendingMoving; // Reparent: the entities to move (m_pendingTarget: the new parent)

    AssetDragPayload m_dropScratch; // a delivered drop is copied here
};