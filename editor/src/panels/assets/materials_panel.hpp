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
//   - The selected material, in groups (PBR step 3c):
//       Base Colour  texture, tint
//       Surface      metallic / roughness texture, metallic, roughness
//       Normal       normal map, strength
//       Occlusion    occlusion texture, strength
//       Emission     emissive texture, colour, intensity
//       Alpha        mode, cutoff (Mask only)
//     Edits apply at once to every entity using the material, but are only
//     written when saved — the Save button here, or Ctrl+S (which also saves
//     the scene).
//   - Revert goes back to what is on disk.
//   - A texture dragged from the Content Browser onto any texture slot sets
//     that slot (only a texture: anything else gets the red "refused" outline).
//   - Read-only while playing: materials are assets, not scene state, so Stop
//     could not undo an edit made in Play.
//   - If the file changed on disk while there are unsaved edits, the panel
//     says so: Save overwrites the file, Revert loads the disk version.
//
// Everything stateful lives in MaterialEditor; this class only draws it.
// Slot table and value clamping: material_fields.hpp (tested without ImGui).
//
// Undo (Phase 20, Step 5): edits go through EditorCommands — one step each,
// a drag (ImGui's active widget: a slider, a colour) one step for the whole
// drag. Save and Revert are not undo steps: they decide what is on disk.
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

    // One texture slot (MaterialFields::kTextureSlots[slot]): a combo of every
    // texture asset plus "(none)", and a drop target for a dragged texture.
    // Writes the choice into `edited`; true if it changed.
    bool DrawTextureSlot(uint32_t slot, MaterialData& edited, bool readOnly);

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