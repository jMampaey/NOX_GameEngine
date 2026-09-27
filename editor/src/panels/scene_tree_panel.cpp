#include "scene_tree_panel.hpp"
#include <imgui.h>

void SceneTreePanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    if (!m_scene) {
        ImGui::TextDisabled("No scene loaded");
        ImGui::End();
        return;
    }

    static EntityID roots[256];
    const uint32_t root_count = m_scene->GetRootEntities(roots, 256);

    for (uint32_t i = 0; i < root_count; ++i) DrawEntityNode(roots[i]);

    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) m_selected = INVALID_ENTITY;

    ImGui::End();
}

void SceneTreePanel::DrawEntityNode(const EntityID entity) {
    char name[64] = {};
    m_scene->GetEntityName(entity, name, sizeof(name));

    EntityID children[256];
    uint32_t child_count = 0;
    m_scene->GetChildren(entity, children, 256, &child_count);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;

    if (child_count == 0) flags |= ImGuiTreeNodeFlags_Leaf;
    if (m_selected == entity) flags |= ImGuiTreeNodeFlags_Selected;

    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "%s", name);

    if (ImGui::IsItemClicked()) m_selected = entity;

    if (open) {
        for (uint32_t i = 0; i < child_count; ++i) DrawEntityNode(children[i]);
        ImGui::TreePop();
    }
}