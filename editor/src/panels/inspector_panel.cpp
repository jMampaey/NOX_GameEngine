#include "inspector_panel.hpp"
#include "math.hpp"
#include <imgui.h>

void InspectorPanel::Draw() {
    ImGui::Begin("Inspector");

    EntityID selected = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;

    if (!m_scene || selected == INVALID_ENTITY) {
        ImGui::TextDisabled("Nothing selected");
        ImGui::End();
        return;
    }

    char name[64];
    m_scene->GetEntityName(selected, name, sizeof(name));
    ImGui::TextUnformatted(name);
    ImGui::Separator();

    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        mat4 world = {};
        m_scene->GetWorldTransform(selected, &world);

        float pos[3] = {world.m[3][0], world.m[3][1], world.m[3][2]};
        if (ImGui::DragFloat3("Position", pos, 0.1f)) m_scene->SetLocalPosition(selected, {pos[0], pos[1], pos[2]});

        ImGui::BeginDisabled();
        float rot[3] = {0.f, 0.f, 0.f};
        float scale[3] = {1.f, 1.f, 1.f};
        ImGui::DragFloat3("Rotation", rot, 0.1f);
        ImGui::DragFloat3("Scale", scale, 0.1f);
        ImGui::EndDisabled();
    }

    ImGui::End();
}
