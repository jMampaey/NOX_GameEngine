#include "materials_panel.hpp"
#include "panel_utils.hpp"

#include <imgui.h>

#include <algorithm>
#include <vector>

void MaterialsPanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }
    if (!m_assetDatabase || !m_materialRegistry) {
        ImGui::TextDisabled("Asset pipeline not running.");
        ImGui::End();
        return;
    }

    std::vector<const AssetRecord*> materials;
    m_assetDatabase->ForEach(AssetType::Material, [&](const AssetRecord& r) { materials.push_back(&r); });
    std::sort(materials.begin(), materials.end(),
              [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });

    ImGui::TextDisabled("Read-only for now: edit a material's .noxmat file (it hot-reloads).");
    ImGui::Separator();

    if (materials.empty()) {
        ImGui::TextDisabled("No material assets. A .noxmat file in game/assets becomes one.");
    }
    for (const AssetRecord* record : materials) DrawMaterial(*record);

    ImGui::End();
}

void MaterialsPanel::DrawMaterial(const AssetRecord& record) const {
    ImGui::PushID(&record);

    const MaterialData* data = m_materialRegistry->Get(record.id);
    if (!data) m_materialRegistry->Request(record.id); // loaded at the next FlushPending

    // Tint swatch (white while not loaded), then name and path
    float rgba[4];
    PanelUtils::UnpackTint(data ? data->tint : 0xFFFFFFFF, rgba);
    ImGui::ColorButton("##tint", ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]),
                       ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_AlphaPreviewHalf);
    ImGui::SameLine();
    ImGui::TextUnformatted(AssetDatabase::DisplayName(record).c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", record.sourcePath.c_str());

    ImGui::Indent();
    if (!data) {
        ImGui::TextDisabled("loading...");
    } else {
        ImGui::TextDisabled("texture: %s", data->texture.IsValid() ? TextureName(data->texture).c_str() : "(none)");
        ImGui::TextDisabled("tint:    %08X", data->tint);
    }
    ImGui::Unindent();

    ImGui::PopID();
}

std::string MaterialsPanel::TextureName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);
    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "... (missing)";
}