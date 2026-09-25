#pragma once

#include "i_panel.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"

// ── MaterialsPanel ─────────────────────────────────────────────────────────
// Editor window for the shared material library (MaterialRegistry).
//
//   - "New Material" creates a default (white, untextured) entry.
//   - Each entry can be renamed, given a texture from the TextureRegistry,
//     given a base tint, or deleted.
//   - Edits affect every entity that uses the material; per-entity tint
//     overrides stay in the Inspector.
//
// Closed by default. Opened from Window > Materials, closed with the window's
// close button. Draw() does nothing while closed.

class MaterialsPanel : public IPanel {
public:
    void SetTextureRegistry(TextureRegistry* r)   { m_textureRegistry  = r; }
    void SetMaterialRegistry(MaterialRegistry* r) { m_materialRegistry = r; }

    // Bound to the Window menu item — ImGui toggles it through the pointer
    [[nodiscard]] bool* OpenFlag() { return &m_open; }

    void Draw() override;

private:
    void DrawMaterialEntry(MaterialHandle handle, const MaterialAsset& asset,
                           MaterialHandle& pendingDelete);

    TextureRegistry*  m_textureRegistry  = nullptr;
    MaterialRegistry* m_materialRegistry = nullptr;
    bool              m_open             = false;
};