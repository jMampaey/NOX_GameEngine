#pragma once

#include "i_panel.hpp"
#include "i_scene.hpp"
#include "scene_tree_panel.hpp"
#include "texture_registry.hpp"

// ── InspectorPanel ─────────────────────────────────────────────────────────
// Displays transform and component data for the entity selected in the
// SceneTreePanel. Also shows a read-only Materials section listing all
// textures currently loaded in the TextureRegistry.

class InspectorPanel : public IPanel {
public:
    void SetScene(IScene* scene)              { m_scene          = scene; }
    void SetSceneTree(SceneTreePanel* tree)   { m_treePanel      = tree; }
    void SetTextureRegistry(TextureRegistry* r) { m_textureRegistry = r; }

    void Draw() override;

private:
    IScene*          m_scene           = nullptr;
    SceneTreePanel*  m_treePanel       = nullptr;
    TextureRegistry* m_textureRegistry = nullptr;
};