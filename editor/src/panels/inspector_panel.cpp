#include "inspector_panel.hpp"
#include "panel_utils.hpp"
#include "math.hpp"
#include <imgui.h>

void InspectorPanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    const EntityID selected = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;

    if (!m_scene || selected == INVALID_ENTITY) {
        ImGui::TextDisabled("Nothing selected");
    } else {
        char name[64];
        m_scene->GetEntityName(selected, name, sizeof(name));
        ImGui::TextUnformatted(name);
        ImGui::Separator();

        DrawTransformSection(selected);
        DrawMaterialSection(selected);
    }

    ImGui::End();
}

// ── Transform ──────────────────────────────────────────────────────────────

void InspectorPanel::DrawTransformSection(const EntityID selected) {
    if (!ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) return;

    vec3 pos = {}, rot = {}, scale = {1.f, 1.f, 1.f};
    m_scene->GetLocalTransform(selected, &pos, &rot, &scale);

    float pos_f[3]   = {pos.x,   pos.y,   pos.z};
    float rot_f[3]   = {rot.x,   rot.y,   rot.z};
    float scale_f[3] = {scale.x, scale.y, scale.z};

    bool edited = false;
    if (ImGui::DragFloat3("Position", pos_f, 0.1f)) {
        m_scene->SetLocalPosition(selected, {pos_f[0], pos_f[1], pos_f[2]});
        edited = true;
    }

    if (ImGui::DragFloat3("Rotation", rot_f, 0.1f)) {
        m_scene->SetLocalRotation(selected, {rot_f[0], rot_f[1], rot_f[2]});
        edited = true;
    }

    if (ImGui::DragFloat3("Scale", scale_f, 0.01f)) {
        m_scene->SetLocalScale(selected, {scale_f[0], scale_f[1], scale_f[2]});
        edited = true;
    }

    // While playing, move the physics body along — the inspector knows it made
    // an edit, so no guessing from float comparisons (Phase 14, Step 3)
    if (edited && m_play) m_play->OnTransformEdited(selected);
    if (edited) MarkDirty();
}

// ── Per-entity material ────────────────────────────────────────────────────

void InspectorPanel::DrawMaterialSection(const EntityID selected) {
    if (!m_materialRegistry) return;

    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen)) return;

    MaterialHandle current = INVALID_MATERIAL;
    uint32_t       tint    = 0xFFFFFFFF;
    m_scene->GetMaterial(selected, &current, &tint);

    const MaterialAsset* currentAsset = m_materialRegistry->Get(current);
    const char* preview = currentAsset ? currentAsset->name : "(none)";

    // "##picker" keeps the displayed label "Material" but gives the combo a
    // different ID from the "Material" collapsing header above — same label in
    // the same ID scope hashes to the same ID and ImGui flags a conflict.
    if (ImGui::BeginCombo("Material##picker", preview)) {
        if (ImGui::Selectable("(none)", current == INVALID_MATERIAL)) {
            m_scene->SetMaterial(selected, INVALID_MATERIAL); // removes the component
            MarkDirty();
        }

        m_materialRegistry->ForEach([&](const MaterialHandle handle, const MaterialAsset& asset) {
            ImGui::PushID(static_cast<int>(handle)); // names are not unique; handles are
            // Keep the entity's tint override when switching material
            if (ImGui::Selectable(asset.name, handle == current)) {
                m_scene->SetMaterial(selected, handle, tint);
                MarkDirty();
            }
            ImGui::PopID();
        });
        ImGui::EndCombo();
    }

    // The tint override lives on the MaterialComponent, so it only exists
    // while a material is assigned.
    if (current == INVALID_MATERIAL) {
        ImGui::TextDisabled("No material — renders with the white fallback");
        return;
    }

    float tint_f[4];
    PanelUtils::UnpackTint(tint, tint_f);
    if (ImGui::ColorEdit4("Tint override", tint_f)) {
        m_scene->SetMaterial(selected, current, PanelUtils::PackTint(tint_f));
        MarkDirty();
    }

    if (!currentAsset)
        ImGui::TextDisabled("Assigned material was deleted — using the white fallback");
}