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
        vec3 pos = {}, rot = {}, scale = {1.f, 1.f, 1.f};
        m_scene->GetLocalTransform(selected, &pos, &rot, &scale);

        float pos_f[3] = {pos.x, pos.y, pos.z};
        float rot_f[3] = {rot.x, rot.y, rot.z};
        float scale_f[3] = {scale.x, scale.y, scale.z};

        if (ImGui::DragFloat3("Position", pos_f, 0.1f)) m_scene->SetLocalPosition(
            selected, {pos_f[0], pos_f[1], pos_f[2]});

        ImGui::BeginDisabled();
        ImGui::DragFloat3("Rotation", rot_f, 0.1f);
        ImGui::DragFloat3("Scale", scale_f, 0.1f);
        ImGui::EndDisabled();
    }

    ImGui::End();
}
