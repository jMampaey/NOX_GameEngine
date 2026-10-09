#include "materials_panel.hpp"
#include "editor_theme.hpp"
#include "panel_utils.hpp"

#include <imgui.h>
#include <imgui_internal.h> // ImGui::GetActiveID: one undo step per tint drag

#include <algorithm>
#include <vector>

namespace {
    const ImVec4 kWarningColor = {1.00f, 0.80f, 0.30f, 1.f}; // the toast colours
    const ImVec4 kInfoColor    = {0.55f, 0.80f, 1.00f, 1.f};
}

void MaterialsPanel::Draw() {
    if (m_focusNext) {
        ImGui::SetNextWindowFocus(); // also brings a docked tab to the front
        m_focusNext = false;
    }
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }
    if (!m_assetDatabase || !m_materialRegistry || !m_editor) {
        ImGui::TextDisabled("Asset pipeline not running.");
        ImGui::End();
        return;
    }

    DrawList();
    ImGui::Separator();
    DrawDetails();
    ImGui::End();
}

void MaterialsPanel::DrawList() {
    std::vector<const AssetRecord*> materials;
    m_assetDatabase->ForEach(AssetType::Material, [&](const AssetRecord& r) { materials.push_back(&r); });
    std::sort(materials.begin(), materials.end(),
              [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });

    // The selected material may have been deleted
    if (m_selected.IsValid() && !m_assetDatabase->Find(m_selected)) m_selected = INVALID_ASSET;

    const float listHeight = std::max(120.f * nox::editor::GetDpiScale(), ImGui::GetContentRegionAvail().y * 0.4f);
    // `true` = bordered: ImGui guarantees it equals ImGuiChildFlags_Border(s) in every version
    ImGui::BeginChild("material_list", {0.f, listHeight}, true);
    if (materials.empty()) ImGui::TextDisabled("No material assets. New ones are created in the Content Browser.");

    for (const AssetRecord* record : materials) {
        ImGui::PushID(record);
        const MaterialData* data = m_materialRegistry->Get(record->id);
        if (!data) m_materialRegistry->Request(record->id); // loaded at the next FlushPending

        // Tint swatch (white while not loaded), then the name; '*' = unsaved edits
        float rgba[4];
        PanelUtils::UnpackTint(data ? data->tint : 0xFFFFFFFF, rgba);
        ImGui::ColorButton("##tint", ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]),
                           ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker |
                               ImGuiColorEditFlags_AlphaPreviewHalf,
                           {ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()});
        ImGui::SameLine();
        const std::string label = AssetDatabase::DisplayName(*record) + (m_editor->IsDirty(record->id) ? "*" : "");
        if (ImGui::Selectable(label.c_str(), record->id == m_selected)) m_selected = record->id;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", record->sourcePath.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void MaterialsPanel::DrawDetails() {
    const AssetRecord* record = m_selected.IsValid() ? m_assetDatabase->Find(m_selected) : nullptr;
    if (!record) {
        ImGui::TextDisabled("Select a material to edit it.");
        return;
    }

    ImGui::TextUnformatted(AssetDatabase::DisplayName(*record).c_str());
    ImGui::TextDisabled("%s", record->sourcePath.c_str());

    const MaterialData* loaded = m_materialRegistry->Get(m_selected);
    if (!loaded) {
        m_materialRegistry->Request(m_selected);
        ImGui::TextDisabled("loading...");
        return;
    }

    const bool readOnly = !m_editor->IsEditable();
    MaterialData edited = *loaded;
    bool         changed = false;

    ImGui::BeginDisabled(readOnly);

    // ── Texture: any texture asset ─────────────────────────────────────────
    const char* none    = "(none)";
    const std::string preview = edited.texture.IsValid() ? TextureName(edited.texture) : std::string(none);
    const bool comboOpen = ImGui::BeginCombo("Texture", preview.c_str());

    // A texture dropped from the Content Browser. Only on the closed combo (an
    // open one has already begun its popup window), and only when editable.
    if (!comboOpen && !readOnly) {
        AssetDragPayload drop;
        AssetID          dropped;
        if (PanelUtils::AssetDropTarget(
                [](const AssetDragPayload& p) { return AssetDragDrop::AcceptsField(p, AssetType::Texture, nullptr); },
                &drop) &&
            AssetDragDrop::AcceptsField(drop, AssetType::Texture, &dropped)) {
            edited.texture = dropped;
            changed        = true;
        }
    }

    if (comboOpen) {
        if (ImGui::Selectable(none, !edited.texture.IsValid())) {
            edited.texture = INVALID_ASSET;
            changed        = true;
        }
        std::vector<const AssetRecord*> textures;
        m_assetDatabase->ForEach(AssetType::Texture, [&](const AssetRecord& r) { textures.push_back(&r); });
        std::sort(textures.begin(), textures.end(),
                  [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });
        for (size_t i = 0; i < textures.size(); ++i) {
            ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
            if (ImGui::Selectable(AssetDatabase::DisplayName(*textures[i]).c_str(), textures[i]->id == edited.texture)) {
                edited.texture = textures[i]->id;
                changed        = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", textures[i]->sourcePath.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (edited.texture.IsValid() && !m_assetDatabase->Find(edited.texture))
        ImGui::TextColored(kWarningColor, "The texture asset no longer exists - drawn untextured");

    // ── Tint ───────────────────────────────────────────────────────────────
    float rgba[4];
    PanelUtils::UnpackTint(edited.tint, rgba);
    if (ImGui::ColorEdit4("Tint", rgba)) {
        edited.tint = PanelUtils::PackTint(rgba);
        changed     = true;
    }
    ImGui::EndDisabled();

    // A refused edit (a reload is pending) is simply sent again next frame.
    // Through the commands it is an undo step; a drag is one step.
    if (changed) {
        if (m_commands) {
            if (const ImGuiID active = ImGui::GetActiveID(); active != 0) {
                m_commands->BeginMerge(active);
                m_mergeId = active;
            }
            m_commands->EditMaterial(m_selected, edited, AssetDatabase::DisplayName(*record));
        } else {
            m_editor->Edit(m_selected, edited);
        }
    }
    if (m_mergeId != 0 && ImGui::GetActiveID() != m_mergeId) {
        if (m_commands) m_commands->EndMerge();
        m_mergeId = 0;
    }

    // ── Save / Revert and what state it is in ──────────────────────────────
    const bool dirty  = m_editor->IsDirty(m_selected);
    const bool saving = m_editor->IsSaving(m_selected);
    ImGui::Dummy({0.f, 4.f * nox::editor::GetDpiScale()});

    ImGui::BeginDisabled(readOnly || !dirty);
    if (ImGui::Button("Save")) m_editor->Save(m_selected);
    ImGui::SameLine();
    if (ImGui::Button("Revert")) m_editor->Revert(m_selected);
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (readOnly)    ImGui::TextDisabled("Read-only while playing");
    else if (saving) ImGui::TextColored(kInfoColor, "Saving...");
    else if (dirty)  ImGui::TextColored(kWarningColor, "Unsaved changes (Ctrl+S saves everything)");
    else             ImGui::TextDisabled("Saved");

    if (m_editor->HasDiskChange(m_selected)) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(kWarningColor,
                           "The file changed on disk. Save overwrites it with your edits; Revert loads the disk version.");
        ImGui::PopTextWrapPos();
    }
}

std::string MaterialsPanel::TextureName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);
    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "... (missing)";
}