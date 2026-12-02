#include "materials_panel.hpp"
#include "material_fields.hpp"
#include "editor_theme.hpp"
#include "model_meta.hpp" // SplitSubAssetPath
#include "panel_utils.hpp"

#include <imgui.h>
#include <imgui_internal.h> // ImGui::GetActiveID: one undo step per drag

#include <algorithm>
#include <vector>

namespace {
    const ImVec4 kWarningColor = {1.00f, 0.80f, 0.30f, 1.f}; // the toast colours
    const ImVec4 kInfoColor    = {0.55f, 0.80f, 1.00f, 1.f};

    // A collapsible group, open the first time it is shown
    bool Group(const char* label) { return ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen); }

    // The last item's tooltip
    void Tooltip(const char* text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    }

    // A 0-1 factor slider; true if it changed
    bool Factor(const char* label, float* value, const char* tooltip) {
        const bool changed = ImGui::SliderFloat(label, value, 0.f, 1.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        Tooltip(tooltip);
        return changed;
    }

    // "props/crate.glb" → "crate.glb"
    std::string FileNameOf(const std::string& path) {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }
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
    m_extractPopup.Draw(m_watcher); // at window level, outside the child windows
    ImGui::End();
}

void MaterialsPanel::DrawList() {
    std::vector<const AssetRecord*> materials;
    m_assetDatabase->ForEach(AssetType::Material, [&](const AssetRecord& r) { materials.push_back(&r); });
    std::sort(materials.begin(), materials.end(),
              [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });

    // The selected material may have been deleted
    if (m_selected.IsValid() && !m_assetDatabase->Find(m_selected)) m_selected = INVALID_ASSET;

    const float listHeight = std::max(120.f * nox::editor::GetDpiScale(), ImGui::GetContentRegionAvail().y * 0.3f);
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

bool MaterialsPanel::DrawTextureSlot(const uint32_t slot, MaterialData& edited, const bool readOnly) {
    const MaterialFields::TextureSlot& info    = MaterialFields::kTextureSlots[slot];
    AssetID&                           texture = MaterialFields::Texture(edited, slot);
    bool                               changed = false;

    ImGui::PushID(static_cast<int>(slot));
    const char*       none      = "(none)";
    const std::string preview   = texture.IsValid() ? TextureName(texture) : std::string(none);
    const bool        comboOpen = ImGui::BeginCombo(info.label, preview.c_str());
    if (!comboOpen) Tooltip(info.tooltip);

    // A texture dropped from the Content Browser. Only on the closed combo (an
    // open one has already begun its popup window), and only when editable.
    if (!comboOpen && !readOnly) {
        AssetDragPayload drop;
        AssetID          dropped;
        if (PanelUtils::AssetDropTarget(
                [](const AssetDragPayload& p) { return AssetDragDrop::AcceptsField(p, AssetType::Texture, nullptr); },
                &drop) &&
            AssetDragDrop::AcceptsField(drop, AssetType::Texture, &dropped)) {
            texture = dropped;
            changed = true;
        }
    }

    if (comboOpen) {
        if (ImGui::Selectable(none, !texture.IsValid())) {
            texture = INVALID_ASSET;
            changed = true;
        }
        std::vector<const AssetRecord*> textures;
        m_assetDatabase->ForEach(AssetType::Texture, [&](const AssetRecord& r) { textures.push_back(&r); });
        std::sort(textures.begin(), textures.end(),
                  [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });
        for (size_t i = 0; i < textures.size(); ++i) {
            ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
            if (ImGui::Selectable(AssetDatabase::DisplayName(*textures[i]).c_str(), textures[i]->id == texture)) {
                texture = textures[i]->id;
                changed = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", textures[i]->sourcePath.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (texture.IsValid() && !m_assetDatabase->Find(texture))
        ImGui::TextColored(kWarningColor, "The texture asset no longer exists - the slot's default is used");
    ImGui::PopID();
    return changed;
}

bool MaterialsPanel::DrawOrigin(const AssetRecord& record) {
    // Embedded in a model: read-only, with Extract
    std::string model, key;
    if (SplitSubAssetPath(record.sourcePath, &model, &key)) {
        ImGui::TextColored(kInfoColor, "Embedded in %s - read-only", FileNameOf(model).c_str());
        ImGui::SameLine();
        const bool extracted = m_assetDatabase->IsExtracted(model, key);
        ImGui::BeginDisabled(extracted || !m_watcher);
        if (ImGui::SmallButton("Extract..."))
            m_extractPopup.Open(model, {key}, {AssetDatabase::SubAssetName(record)});
        ImGui::EndDisabled();
        Tooltip(extracted ? "Already extracted - the model uses the extracted .noxmat; edit that one"
                          : "Write it as a .noxmat you can edit; the model then uses that instead");
        return true;
    }

    // Extracted from a model: Use embedded points the model back at its own
    if (const AssetDatabase::MaterialOrigin* origin = m_assetDatabase->ExtractedFrom(record.id)) {
        ImGui::TextColored(kInfoColor, "Extracted from %s", FileNameOf(origin->model).c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_watcher);
        if (ImGui::SmallButton("Use embedded") && m_watcher)
            m_watcher->RequestUseEmbeddedMaterial(origin->model, origin->key);
        ImGui::EndDisabled();
        Tooltip("The model goes back to its embedded material. This file stays, unused by the model.");
    }
    return false;
}

void MaterialsPanel::DrawDetails() {
    const AssetRecord* record = m_selected.IsValid() ? m_assetDatabase->Find(m_selected) : nullptr;
    if (!record) {
        ImGui::TextDisabled("Select a material to edit it.");
        return;
    }

    ImGui::TextUnformatted(AssetDatabase::DisplayName(*record).c_str());
    ImGui::TextDisabled("%s", record->sourcePath.c_str());
    const bool embedded = DrawOrigin(*record);

    const MaterialData* loaded = m_materialRegistry->Get(m_selected);
    if (!loaded) {
        m_materialRegistry->Request(m_selected);
        ImGui::TextDisabled("loading...");
        return;
    }

    const bool   playing  = !m_editor->IsEditable();
    const bool   readOnly = playing || embedded; // an embedded material has no file to save (E4)
    MaterialData edited   = *loaded;
    bool         changed  = false;

    // ── Save / Revert and what state it is in (above the fields: always visible)
    const bool dirty  = m_editor->IsDirty(m_selected);
    const bool saving = m_editor->IsSaving(m_selected);

    ImGui::BeginDisabled(readOnly || !dirty);
    if (ImGui::Button("Save")) m_editor->Save(m_selected);
    ImGui::SameLine();
    if (ImGui::Button("Revert")) m_editor->Revert(m_selected);
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (embedded)     ImGui::TextDisabled("Extract it to edit it");
    else if (playing) ImGui::TextDisabled("Read-only while playing");
    else if (saving)  ImGui::TextColored(kInfoColor, "Saving...");
    else if (dirty)   ImGui::TextColored(kWarningColor, "Unsaved changes (Ctrl+S saves everything)");
    else              ImGui::TextDisabled("Saved");

    if (m_editor->HasDiskChange(m_selected)) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(kWarningColor,
                           "The file changed on disk. Save overwrites it with your edits; Revert loads the disk version.");
        ImGui::PopTextWrapPos();
    }
    ImGui::Dummy({0.f, 4.f * nox::editor::GetDpiScale()});

    // ── The fields, in groups ──────────────────────────────────────────────
    ImGui::BeginChild("material_fields");
    ImGui::BeginDisabled(readOnly);

    if (Group("Base Colour")) {
        changed |= DrawTextureSlot(0, edited, readOnly);
        float rgba[4];
        PanelUtils::UnpackTint(edited.tint, rgba);
        if (ImGui::ColorEdit4("Tint", rgba, ImGuiColorEditFlags_AlphaPreviewHalf)) {
            edited.tint = PanelUtils::PackTint(rgba);
            changed     = true;
        }
        Tooltip("Base colour, multiplied with the texture. Alpha is the material's alpha (used by Mask).");
    }

    if (Group("Surface")) {
        changed |= DrawTextureSlot(1, edited, readOnly);
        changed |= Factor("Metallic", &edited.metallic, "0 = dielectric (plastic, stone), 1 = metal.");
        changed |= Factor("Roughness", &edited.roughness, "0 = mirror-smooth, 1 = fully rough.");
    }

    if (Group("Normal")) {
        changed |= DrawTextureSlot(2, edited, readOnly);
        if (ImGui::SliderFloat("Normal Strength", &edited.normalStrength, 0.f, 2.f, "%.3f")) changed = true;
        Tooltip("Scales the normal map's bumps; 0 = flat. Ctrl+click to type a value above 2.");
    }

    if (Group("Occlusion")) {
        changed |= DrawTextureSlot(3, edited, readOnly);
        changed |= Factor("Occlusion Strength", &edited.occlusionStrength,
                          "How much the occlusion texture darkens ambient light; 0 = none.");
    }

    if (Group("Emission")) {
        changed |= DrawTextureSlot(4, edited, readOnly);
        float rgba[4];
        PanelUtils::UnpackTint(edited.emissive, rgba);
        if (ImGui::ColorEdit3("Emissive Colour", rgba)) {
            rgba[3]         = 1.f; // alpha is unused; keep it opaque
            edited.emissive = PanelUtils::PackTint(rgba);
            changed         = true;
        }
        if (ImGui::DragFloat("Emissive Intensity", &edited.emissiveIntensity, 0.05f, 0.f,
                             MaterialFields::kMaxEmissiveIntensity, "%.2f", ImGuiSliderFlags_AlwaysClamp))
            changed = true;
        Tooltip("Light the surface gives off, in the same units as light intensity; 0 = none.");
    }

    if (Group("Alpha")) {
        if (ImGui::BeginCombo("Alpha Mode", MaterialFields::AlphaModeLabel(edited.alphaMode))) {
            for (uint32_t i = 0; i < MATERIAL_ALPHA_MODE_COUNT; ++i) {
                const auto mode = static_cast<MaterialAlphaMode>(i);
                if (ImGui::Selectable(MaterialFields::AlphaModeLabel(mode), mode == edited.alphaMode) &&
                    mode != edited.alphaMode) {
                    edited.alphaMode = mode;
                    changed          = true;
                }
            }
            ImGui::EndCombo();
        }
        Tooltip("Opaque ignores alpha. Mask cuts away pixels whose alpha is below the cutoff (foliage, fences).");
        if (edited.alphaMode == MaterialAlphaMode::Mask)
            changed |= Factor("Alpha Cutoff", &edited.alphaCutoff, "Pixels with alpha below this are not drawn.");
    }

    ImGui::EndDisabled();
    ImGui::EndChild();

    // An embedded material can't be edited (the fields are disabled, but a
    // drop or a typed value must not get through either)
    if (readOnly) changed = false;

    // Typed values (Ctrl+click) are not clamped by ImGui: keep the material
    // valid, or the editor would refuse the edit
    if (changed) MaterialFields::Clamp(edited);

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
}

std::string MaterialsPanel::TextureName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);
    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "... (missing)";
}