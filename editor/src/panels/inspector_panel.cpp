#include "inspector_panel.hpp"
#include "math.hpp"
#include <imgui.h>
#include <cstdio>

void InspectorPanel::Draw() {
    if (!ImGui::Begin("Inspector")) {
        ImGui::End();
        return;
    }

    // ── Entity transform ───────────────────────────────────────────────────
    const EntityID selected = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;

    if (!m_scene || selected == INVALID_ENTITY) {
        ImGui::TextDisabled("Nothing selected");
    } else {
        char name[64];
        m_scene->GetEntityName(selected, name, sizeof(name));
        ImGui::TextUnformatted(name);
        ImGui::Separator();

        if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
            vec3 pos = {}, rot = {}, scale = {1.f, 1.f, 1.f};
            m_scene->GetLocalTransform(selected, &pos, &rot, &scale);

            float pos_f[3]   = {pos.x,   pos.y,   pos.z};
            float rot_f[3]   = {rot.x,   rot.y,   rot.z};
            float scale_f[3] = {scale.x, scale.y, scale.z};

            if (ImGui::DragFloat3("Position", pos_f, 0.1f))
                m_scene->SetLocalPosition(selected, {pos_f[0], pos_f[1], pos_f[2]});

            if (ImGui::DragFloat3("Rotation", rot_f, 0.1f))
                m_scene->SetLocalRotation(selected, {rot_f[0], rot_f[1], rot_f[2]});

            if (ImGui::DragFloat3("Scale", scale_f, 0.01f))
                m_scene->SetLocalScale(selected, {scale_f[0], scale_f[1], scale_f[2]});
        }
    }

    // ── Materials ──────────────────────────────────────────────────────────
    // Shows all textures currently loaded in the TextureRegistry.
    // Per-entity material assignment is planned for Phase 12.
    if (m_textureRegistry) {
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::BeginTable("tex_table", 2,
                ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp);
            ImGui::TableSetupColumn("Texture", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Handle",  ImGuiTableColumnFlags_WidthFixed, 55.f);
            ImGui::TableHeadersRow();

            m_textureRegistry->ForEach([](const char* path, TextureHandle handle) {
                // Show just the filename, not the full path
                const char* name = path;
                for (const char* p = path; *p; ++p)
                    if (*p == '/' || *p == '\\') name = p + 1;

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(name);
                ImGui::TableSetColumnIndex(1);

                char buf[16];
                snprintf(buf, sizeof(buf), "%u", handle);
                ImGui::TextDisabled("%s", buf);
            });

            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::TextDisabled("Per-entity assignment: Phase 12");
        }
    }

    ImGui::End();
}