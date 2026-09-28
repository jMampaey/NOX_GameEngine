#include "materials_panel.hpp"
#include "panel_utils.hpp"
#include <imgui.h>
#include <cstdio>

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

    if (ImGui::Button("New Material"))
        m_materialRegistry->Create("New Material");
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
    if (pendingDelete != INVALID_MATERIAL)
        m_materialRegistry->Destroy(pendingDelete);

    ImGui::End();
}

void MaterialsPanel::DrawMaterialEntry(const MaterialHandle handle, const MaterialAsset& assetRef,
                                       MaterialHandle& pendingDelete) {
    // Work on a copy: Rename/SetMaterial below write to the slot assetRef points at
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
        if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
            m_materialRegistry->Rename(handle, nameBuf);

        // Texture — picked from whatever is loaded in the TextureRegistry
        Material mat = asset.mat;
        const char* texPreview = "(none - white)";
        std::string texPreviewText;
        if (m_textureRegistry) {
            m_textureRegistry->ForEach([&](const AssetID& id, const TextureHandle tex) {
                if (tex == mat.texture) texPreviewText = TextureName(id);
            });
            if (!texPreviewText.empty()) texPreview = texPreviewText.c_str();
        }

        if (ImGui::BeginCombo("Texture", texPreview)) {
            if (ImGui::Selectable("(none - white)", mat.texture == INVALID_TEXTURE)) {
                mat.texture = INVALID_TEXTURE;
                m_materialRegistry->SetMaterial(handle, mat);
            }
            if (m_textureRegistry) {
                m_textureRegistry->ForEach([&](const AssetID& id, const TextureHandle tex) {
                    ImGui::PushID(static_cast<int>(tex)); // two assets may share a file name
                    const bool picked = ImGui::Selectable(TextureName(id).c_str(), tex == mat.texture);
                    ImGui::PopID();
                    if (picked) {
                        mat.texture = tex;
                        m_materialRegistry->SetMaterial(handle, mat);
                    }
                });
            }
            ImGui::EndCombo();
        }

        // Base tint — shared by every entity using this material
        float tint_f[4];
        PanelUtils::UnpackTint(mat.tint, tint_f);
        if (ImGui::ColorEdit4("Base tint", tint_f)) {
            mat.tint = PanelUtils::PackTint(tint_f);
            m_materialRegistry->SetMaterial(handle, mat);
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
