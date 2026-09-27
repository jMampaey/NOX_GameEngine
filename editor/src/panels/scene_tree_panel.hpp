#pragma once

#include "i_panel.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── SceneTreePanel ─────────────────────────────────────────────────────────
// Displays the scene hierarchy and manages the selected entity
// InspectorPanel reads the selection via GetSelected()

class SceneTreePanel : public IPanel {
public:
    SceneTreePanel() : IPanel("Scene Tree") {}

    void SetScene(IScene* scene) { m_scene = scene; }

    void Draw() override;
    [[nodiscard]] EntityID GetSelected() const { return m_selected; }
    void SetSelected(const EntityID& entity) { m_selected = entity; }

private:
    void DrawEntityNode(EntityID entity);

    IScene* m_scene = nullptr;
    EntityID m_selected = INVALID_ENTITY;
};