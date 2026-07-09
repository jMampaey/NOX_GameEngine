#pragma once

#include "i_panel.hpp"
#include "i_scene.hpp"
#include "scene_tree_panel.hpp"

// ── InspectorPanel ─────────────────────────────────────────────────────────
// Displays transform and component data for the entity selected in the
// SceneTreePanel. Holds a pointer to the tree panel to read the selection

class InspectorPanel : public IPanel {
public:
    void SetScene(IScene* scene) { m_scene = scene; }
    void SetSceneTree(SceneTreePanel* tree) { m_treePanel = tree; }

    void Draw() override;

private:
    IScene* m_scene = nullptr;
    SceneTreePanel* m_treePanel = nullptr;
};
