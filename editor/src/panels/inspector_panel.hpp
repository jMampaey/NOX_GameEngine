#pragma once

#include "i_panel.hpp"
#include "i_scene.hpp"
#include "scene_tree_panel.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"

// ── InspectorPanel ─────────────────────────────────────────────────────────
// Displays transform and material data for the entity selected in the
// SceneTreePanel.
//
// Material section:
//   - Shows the material currently assigned to the selected entity.
//   - Combo lists all entries in the MaterialRegistry by name.
//   - Selecting an entry calls IScene::SetMaterial on the entity.
//   - ColorEdit4 controls the per-entity tint override independently.
//
// Material library section:
//   - Lists all named materials in the MaterialRegistry.
//   - Supports rename and delete; "New Material" creates a default entry.

class InspectorPanel : public IPanel {
public:
    void SetScene(IScene* scene)                { m_scene            = scene; }
    void SetSceneTree(SceneTreePanel* tree)     { m_treePanel        = tree; }
    void SetTextureRegistry(TextureRegistry* r) { m_textureRegistry  = r; }
    void SetMaterialRegistry(MaterialRegistry* r) { m_materialRegistry = r; }

    void Draw() override;

private:
    void DrawTransformSection(EntityID selected);
    void DrawMaterialSection(EntityID selected);
    void DrawMaterialLibrarySection();

    IScene*           m_scene            = nullptr;
    SceneTreePanel*   m_treePanel        = nullptr;
    TextureRegistry*  m_textureRegistry  = nullptr;
    MaterialRegistry* m_materialRegistry = nullptr;
};