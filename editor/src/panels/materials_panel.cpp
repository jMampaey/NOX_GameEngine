#include "materials_panel.hpp"
#include "panel_utils.hpp"
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <vector>

void MaterialsPanel::Draw() {
    // Only matters if the window ends up floating (it's docked next to
    // Assets by default — see EditorUI::SetupDockspace)
    ImGui::SetNextWindowSize(ImVec2(360.f, 420.f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    if (!m_materialRegistry) {
        ImGui::TextDisabled("No material registry");
        ImGui::End();
        return;
    }

    if (ImGui::Button("New Material")) {
        m_materialRegistry->Create("New Material");
        MarkDirty();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%u / %u", m_materialRegistry->Count(), MATERIAL_REGISTRY_CAPACITY);
    ImGui::Separator();

    if (m_materialRegistry->Count() == 0)
        ImGui::TextDisabled("No materials");

    // Destroy() is not allowed inside ForEach, so the delete is deferred
    MaterialHandle pendingDelete = INVALID_MATERIAL;

    m_materialRegistry->ForEach([&](const MaterialHandle handle, const MaterialAsset& asset) {
        DrawMaterialEntry(handle, asset, pendingDelete);
    });

    // Entities still holding this handle fall back to white via Resolve()
    if (pendingDelete != INVALID_MATERIAL) {
        m_materialRegistry->Destroy(pendingDelete);
        MarkDirty();
    }

    ImGui::End();
}

void MaterialsPanel::DrawMaterialEntry(const MaterialHandle handle, const MaterialAsset& assetRef,
                                       MaterialHandle& pendingDelete) {
    // Work on a copy: Rename / SetTexture / SetTint write to the slot assetRef points at
    const MaterialAsset asset = assetRef;

    ImGui::PushID(static_cast<int>(handle)); // names are not unique; handles are

    // "###node": the ID ignores the visible label, so renaming doesn't
    // change the node's ID and collapse it mid-edit
    char label[96];
    snprintf(label, sizeof(label), "%s (#%u)###node", asset.name, handle);
    if (ImGui::TreeNode(label)) {
        // Name
        char nameBuf[sizeof(MaterialAsset::name)];
        snprintf(nameBuf, sizeof(nameBuf), "%s", asset.name);
        if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf))) {
            m_materialRegistry->Rename(handle, nameBuf);
            MarkDirty();
        }

        // Texture — any texture asset in the project, listed from the asset
        // database. The material stores the asset's ID; the registry is asked
        // to load it at its next FlushPending (Request), which is a safe point
        // for GPU uploads — this panel runs in the middle of the UI frame.
        const std::string preview = asset.texture.IsValid() ? TextureName(asset.texture) : "(none - white)";
        if (ImGui::BeginCombo("Texture", preview.c_str())) {
            if (ImGui::Selectable("(none - white)", !asset.texture.IsValid())) {
                m_materialRegistry->SetTexture(handle, INVALID_ASSET);
                MarkDirty();
            }

            if (m_assetDatabase) {
                // Collect first: selecting writes to the material registry,
                // never while iterating the database
                std::vector<const AssetRecord*> textures;
                m_assetDatabase->ForEach(AssetType::Texture, [&](const AssetRecord& r) { textures.push_back(&r); });
                std::sort(textures.begin(), textures.end(), [](const AssetRecord* x, const AssetRecord* y) {
                    return x->sourcePath < y->sourcePath;
                });

                for (size_t i = 0; i < textures.size(); ++i) {
                    const AssetRecord& record = *textures[i];
                    ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
                    const bool picked = ImGui::Selectable(AssetDatabase::DisplayName(record).c_str(),
                                                          record.id == asset.texture);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", record.sourcePath.c_str());
                    ImGui::PopID();

                    if (picked) {
                        m_materialRegistry->SetTexture(handle, record.id);
                        MarkDirty();
                        if (m_textureRegistry) m_textureRegistry->Request(record.id);
                    }
                }
            }
            ImGui::EndCombo();
        }

        // Base tint — shared by every entity using this material
        float tint_f[4];
        PanelUtils::UnpackTint(asset.tint, tint_f);
        if (ImGui::ColorEdit4("Base tint", tint_f)) {
            m_materialRegistry->SetTint(handle, PanelUtils::PackTint(tint_f));
            MarkDirty();
        }

        if (ImGui::Button("Delete"))
            pendingDelete = handle;

        ImGui::TreePop();
    }

    ImGui::PopID();
}

std::string MaterialsPanel::TextureName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);

    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "..."; // unknown to the database — show the UUID's first group
}
