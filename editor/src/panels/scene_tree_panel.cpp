#include "scene_tree_panel.hpp"
#include <imgui.h>

void SceneTreePanel::Draw() {
    ImGui::Begin("Scene Tree");

    if (!m_scene) {
        ImGui::TextDisabled("No scene loaded");
        ImGui::End();
        return;
    }

    static EntityID roots[256];
    uint32_t root_count = m_scene->GetRootEntities(roots, 256);

    for (uint32_t i = 0; i < root_count; ++i) DrawEntityNode(roots[i]);

    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) m_selected = INVALID_ENTITY;

    ImGui::End();
}

void SceneTreePanel::DrawEntityNode(EntityID id) {
    char name[64];
    m_scene->GetEntityName(id, name, sizeof(name));

    static EntityID children[256];
    uint32_t child_count = 0;
    m_scene->GetChildren(id, children, &child_count);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;

    if (child_count == 0) flags |= ImGuiTreeNodeFlags_Leaf;
    if (m_selected == id) flags |= ImGuiTreeNodeFlags_Selected;

    bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(id)), flags, "%s", name);

    if (ImGui::IsItemClicked()) m_selected = id;

    if (open) {
        for (uint32_t i = 0; i < child_count; ++i) DrawEntityNode(children[i]);
        ImGui::TreePop();
    }
}
