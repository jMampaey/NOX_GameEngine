#pragma once

#include "i_panel.hpp"
#include "i_scene.hpp"
#include "scene_tree_panel.hpp"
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
// The shared material library (create / rename / texture / base tint /
// delete) lives in MaterialsPanel, not here.

class InspectorPanel : public IPanel {
public:
    InspectorPanel() : IPanel("Inspector") {}

    void SetScene(IScene* scene)                  { m_scene            = scene; }
    void SetSceneTree(SceneTreePanel* tree)       { m_treePanel        = tree; }
    void SetMaterialRegistry(MaterialRegistry* r) { m_materialRegistry = r; }

    void Draw() override;

private:
    void DrawTransformSection(EntityID selected);
    void DrawMaterialSection(EntityID selected);

    IScene*           m_scene            = nullptr;
    SceneTreePanel*   m_treePanel        = nullptr;
    MaterialRegistry* m_materialRegistry = nullptr;
};