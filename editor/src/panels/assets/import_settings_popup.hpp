#pragma once

#include "asset_meta.hpp"
#include "cooker.hpp" // AssetTypeFromSourcePath
#include "asset_watcher.hpp"
#include "editor_theme.hpp"
#include "model_meta.hpp"

#include <imgui.h>

#include <cmath>
#include <string>

// ── Import Settings dialog (glTF import, E5) ───────────────────────────────
//
// What the Content Browser's "Import Settings..." opens, for:
//   - a model (.gltf / .glb): scale, tangents, import materials
//   - a texture file (.png, ...): usage, flip green
//   - a model's embedded texture ("<model>|<key>"): usage, flip green
// The current values are read from the .meta when the dialog opens (only
// reading: the watcher stays the only writer). Nothing changes until Apply,
// because a model setting re-cooks the whole model; Revert puts the fields
// back to what is on disk. Apply queues AssetWatcher::RequestModelSettings or
// RequestTextureSettings; failures arrive as EVENT_ASSET_FILE_OP toasts.
//
// Usage: Open(...) from anywhere in the frame, Draw(watcher) once per frame
// at window level.

class ImportSettingsPopup {
public:
    // path: a model file, a texture file or an embedded texture's
    // "<model>|<key>"; name: what the title shows. False (and nothing opens)
    // if its settings can't be read.
    bool Open(const AssetWatcher* watcher, const std::string& path, const std::string& name) {
        if (!watcher) return false;
        std::string file, key;
        const bool  sub      = SplitSubAssetPath(path, &file, &key);
        const std::string meta = watcher->SourceRoot() + "/" + (sub ? file : path) + ".meta";

        AssetType type{};
        m_path = path;
        m_name = name;
        if (sub) { // an embedded texture
            ModelMetaData data;
            if (ReadModelMeta(meta.c_str(), &data) != SubAssetReadResult::Ok) return false;
            const SubAssetEntry* entry = data.Find(key);
            if (!entry || entry->type != AssetType::Texture) return false;
            m_isModel          = false;
            m_loadedUsage      = entry->usage;
            m_loadedFlipGreen  = entry->flipGreen;
        } else if (AssetTypeFromSourcePath(path.c_str(), &type) && type == AssetType::Model) {
            if (!ReadModelImportSettings(meta.c_str(), &m_loadedModel)) return false;
            m_isModel = true;
        } else if (type == AssetType::Texture) {
            AssetMeta textureMeta;
            if (ReadMeta(meta.c_str(), &textureMeta) != MetaReadResult::Ok) return false;
            m_isModel         = false;
            m_loadedUsage     = textureMeta.usage;
            m_loadedFlipGreen = textureMeta.flipGreen;
        } else {
            return false;
        }
        Revert();
        m_openNext = true;
        return true;
    }

    void Draw(AssetWatcher* watcher) {
        constexpr const char* kPopup = "Import Settings###import_settings";
        if (m_openNext) {
            ImGui::OpenPopup(kPopup);
            m_openNext = false;
        }
        ImGui::SetNextWindowSize({420.f * nox::editor::GetDpiScale(), 0.f}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoResize)) return;

        ImGui::TextUnformatted(m_name.c_str());
        ImGui::TextDisabled("%s", m_path.c_str());
        ImGui::Separator();

        if (m_isModel) DrawModelFields();
        else DrawTextureFields();

        ImGui::Separator();
        const bool  changed     = Changed();
        const float buttonWidth = 110.f * nox::editor::GetDpiScale();
        ImGui::BeginDisabled(!changed || !watcher);
        if (ImGui::Button("Apply", {buttonWidth, 0.f}) && watcher) {
            if (m_isModel) watcher->RequestModelSettings(m_path, m_model);
            else watcher->RequestTextureSettings(m_path, m_usage, m_flipGreen);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Revert", {buttonWidth, 0.f})) Revert();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(changed ? "Cancel" : "Close", {buttonWidth, 0.f}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        if (changed && m_isModel)
            ImGui::TextDisabled("Apply re-cooks the whole model.");
        ImGui::EndPopup();
    }

private:
    void DrawModelFields() {
        float scale = m_model.scale;
        if (ImGui::DragFloat("Scale", &scale, 0.01f, 0.0001f, 10000.f, "%.4g", ImGuiSliderFlags_AlwaysClamp) &&
            std::isfinite(scale) && scale > 0.f)
            m_model.scale = scale;
        Tooltip("Uniform scale applied after the file's own transforms. glTF is in metres: 1 keeps it.");

        const char* tangents[] = {"Auto (the file's, else generated)", "Always generate (MikkTSpace)"};
        int         current    = m_model.tangents == ModelTangents::Generate ? 1 : 0;
        if (ImGui::Combo("Tangents", &current, tangents, 2))
            m_model.tangents = current == 1 ? ModelTangents::Generate : ModelTangents::Auto;
        Tooltip("Auto uses the tangents stored in the file when every primitive has them.\n"
                "Generate if a normal map looks lit from the wrong side.");

        ImGui::Checkbox("Import materials", &m_model.importMaterials);
        Tooltip("Off: the meshes draw without the file's materials (white, or the entity's own material).\n"
                "Materials and textures already imported keep their IDs, so turning it back on loses nothing.");
    }

    void DrawTextureFields() {
        const char* usages[] = {"Color (sRGB)", "Data (linear)", "Normal map"};
        int         current  = static_cast<int>(m_usage);
        if (ImGui::Combo("Usage", &current, usages, 3)) m_usage = static_cast<TextureUsage>(current);
        Tooltip("Color: base colour, emissive. Data: roughness, metallic, occlusion, masks. Normal: normal maps.");
        ImGui::Checkbox("Flip green", &m_flipGreen);
        Tooltip("For DirectX-style (-Y) normal maps; the engine and glTF expect +Y.");
    }

    void Revert() {
        m_model     = m_loadedModel;
        m_usage     = m_loadedUsage;
        m_flipGreen = m_loadedFlipGreen;
    }

    [[nodiscard]] bool Changed() const {
        return m_isModel ? !(m_model == m_loadedModel) : (m_usage != m_loadedUsage || m_flipGreen != m_loadedFlipGreen);
    }

    static void Tooltip(const char* text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    }

    std::string         m_path;
    std::string         m_name;
    bool                m_isModel  = false;
    bool                m_openNext = false;

    ModelImportSettings m_loadedModel; // on disk when opened
    ModelImportSettings m_model;       // being edited
    TextureUsage        m_loadedUsage     = TextureUsage::Color;
    TextureUsage        m_usage           = TextureUsage::Color;
    bool                m_loadedFlipGreen = false;
    bool                m_flipGreen       = false;
};