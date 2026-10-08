#pragma once

#include "editor_panel.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "asset_drag_drop.hpp"
#include "play_controller.hpp"
#include "scene_document.hpp"
#include "editor_commands.hpp"
#include "types.hpp"

// ── SceneTreePanel ─────────────────────────────────────────────────────────
// Displays the scene hierarchy and manages the selected entity.
// InspectorPanel reads the selection via GetSelected().
//
// Editing (Phase 14, Step 4) — right-click an entity, or the empty area:
//   Create Empty            (empty area)   a new root
//   Create Child                           a new last child of the entity
//   Rename            F2                   inline text field; Enter keeps, Escape cancels
//   Duplicate         Ctrl+D               the entity and its subtree (SceneEdit::Duplicate)
//   Delete            Del                  the entity AND its subtree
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

    void Draw() override;
    [[nodiscard]] EntityID GetSelected() const { return m_selected; }
    // Selection from outside the tree (picking in the Scene view, ...). The
    // next Draw reveals it: every ancestor is expanded and the row is scrolled
    // into view if it's off screen. Clicks inside the tree don't need that.
    void SetSelected(const EntityID& entity) {
        m_selected       = entity;
        m_renaming       = INVALID_ENTITY;
        m_revealSelected = entity != INVALID_ENTITY;
    }

private:
    enum class Action { None, CreateRoot, CreateChild, Rename, Duplicate, Delete, AssignMesh, AssignMaterial };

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

    EntityID m_selected       = INVALID_ENTITY;
    bool     m_revealSelected = false; // expand + scroll to m_selected on the next Draw

    // Inline rename
    EntityID m_renaming          = INVALID_ENTITY;
    bool     m_renameFocusNeeded = false;
    char     m_renameBuffer[64]  = {};

    // Chosen while drawing, applied after the tree is drawn
    Action   m_pendingAction = Action::None;
    EntityID m_pendingTarget = INVALID_ENTITY;
    AssetID  m_pendingMesh;    // AssignMesh
    AssetID  m_pendingMaterial; // AssignMaterial

    AssetDragPayload m_dropScratch; // a delivered drop is copied here
};