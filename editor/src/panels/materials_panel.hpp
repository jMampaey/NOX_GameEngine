#pragma once

#include "i_panel.hpp"
#include "asset_database.hpp"
#include "material_registry.hpp"
#include "texture_registry.hpp"

#include <string>

// ── MaterialsPanel ─────────────────────────────────────────────────────────
// Materials are assets since Phase 19 (.noxmat files in game/assets). This
// panel lists every material asset the AssetDatabase knows, with its texture
// and tint as currently loaded in the MaterialRegistry.
//
// READ-ONLY for now (Phase 19, Step 3): editing — live in memory, dirty
// tracking, Save / Revert — arrives in Steps 5 and 6. Until then a material
// is edited in its .noxmat file and hot-reloads; New Material is in the
// Content Browser from Step 6 (a .noxmat can be created by hand meanwhile).
//
// Listing a material requests it, so opening the panel loads what it shows.
//
// Closed by default — opened from Window > Materials.

class MaterialsPanel : public IPanel {
public:
    MaterialsPanel() : IPanel("Materials", false) {}

    void SetTextureRegistry(TextureRegistry* r)    { m_textureRegistry  = r; }
    void SetMaterialRegistry(MaterialRegistry* r)  { m_materialRegistry = r; }
    void SetAssetDatabase(const AssetDatabase* db) { m_assetDatabase    = db; }

    void Draw() override;

private:
    void DrawMaterial(const AssetRecord& record) const;

    // Display name of a texture asset: its file name, or the start of its
    // UUID when the database doesn't know it
    [[nodiscard]] std::string TextureName(const AssetID& id) const;

    TextureRegistry*     m_textureRegistry  = nullptr;
    MaterialRegistry*    m_materialRegistry = nullptr;
    const AssetDatabase* m_assetDatabase    = nullptr;
};