#pragma once

#include "i_panel.hpp"
#include "asset_database.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"

#include <string>

// ── MaterialsPanel ─────────────────────────────────────────────────────────
// Editor window for the shared material library (MaterialRegistry).
//
//   - "New Material" creates a default (white, untextured) entry.
//   - Each entry can be renamed, given a texture from the TextureRegistry,
//     given a base tint, or deleted.
//   - Edits affect every entity that uses the material; per-entity tint
//     overrides stay in the Inspector.
//
// Textures are listed by the name of their source file, looked up through the
// AssetDatabase (the registry itself only knows AssetIDs).
//
// Closed by default — opened from Window > Materials.

class MaterialsPanel : public IPanel {
public:
    MaterialsPanel() : IPanel("Materials", false) {}

    void SetTextureRegistry(TextureRegistry* r)      { m_textureRegistry  = r; }
    void SetMaterialRegistry(MaterialRegistry* r)    { m_materialRegistry = r; }
    void SetAssetDatabase(const AssetDatabase* db)   { m_assetDatabase    = db; }

    void Draw() override;

private:
    void DrawMaterialEntry(MaterialHandle handle, const MaterialAsset& asset,
                           MaterialHandle& pendingDelete);

    // Display name of a texture asset: its source file name, or the start of
    // its UUID when the database doesn't know it
    [[nodiscard]] std::string TextureName(const AssetID& id) const;

    TextureRegistry*     m_textureRegistry  = nullptr;
    MaterialRegistry*    m_materialRegistry = nullptr;
    const AssetDatabase* m_assetDatabase    = nullptr;
};
