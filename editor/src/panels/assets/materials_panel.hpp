#pragma once

#include "editor_panel.hpp"
#include "asset_database.hpp"
#include "material_editor.hpp"
#include "material_registry.hpp"
#include "editor_commands.hpp"

#include <string>

// ── MaterialsPanel ─────────────────────────────────────────────────────────
// Editor for material ASSETS (.noxmat files in game/assets, Phase 19).
//
//   - A list of every material asset; one with unsaved edits shows a '*'.
//   - The selected material: texture (any texture asset) and tint. Edits apply
//     at once to every entity using the material, but are only written when
//     saved — the Save button here, or Ctrl+S (which also saves the scene).
//   - Revert goes back to what is on disk.
//   - A texture dragged from the Content Browser onto the Texture field sets it
//     (only a texture: anything else gets the red "refused" outline).
//   - Read-only while playing: materials are assets, not scene state, so Stop
//     could not undo an edit made in Play.
//   - If the file changed on disk while there are unsaved edits, the panel
//     says so: Save overwrites the file, Revert loads the disk version.
//
// Everything stateful lives in MaterialEditor; this class only draws it.
//
// Undo (Phase 20, Step 5): edits go through EditorCommands — one step each,
// a tint drag (ImGui's active widget) one step for the whole drag. Save and
// Revert are not undo steps: they decide what is on disk.
// Listing a material requests it, so opening the panel loads what it shows.
//
// Closed by default — opened from Window > Materials.

class MaterialsPanel : public EditorPanel {
public:
    MaterialsPanel() : EditorPanel("Materials", false) {}

    void SetMaterialRegistry(MaterialRegistry* r)  { m_materialRegistry = r; }
    void SetAssetDatabase(const AssetDatabase* db) { m_assetDatabase    = db; }
    void SetMaterialEditor(MaterialEditor* editor) { m_editor           = editor; }
    void SetCommands(EditorCommands* commands)     { m_commands         = commands; }

    // Opens the panel with this material selected, and brings it to the front
    // (it may be a hidden tab) — the Content Browser's double-click
    void Select(const AssetID& id) {
        m_selected  = id;
        m_focusNext = true;
        SetOpen(true);
    }

    void Draw() override;

private:
    void DrawList();
    void DrawDetails();

    // Display name of a texture asset: its file name, or the start of its
    // UUID when the database doesn't know it
    [[nodiscard]] std::string TextureName(const AssetID& id) const;

    MaterialRegistry*    m_materialRegistry = nullptr;
    const AssetDatabase* m_assetDatabase    = nullptr;
    MaterialEditor*      m_editor           = nullptr;
    EditorCommands*      m_commands         = nullptr;
    uint32_t             m_mergeId          = 0; // ImGui active ID of the merged drag; 0 = none
    AssetID              m_selected;
    bool                 m_focusNext = false;
};