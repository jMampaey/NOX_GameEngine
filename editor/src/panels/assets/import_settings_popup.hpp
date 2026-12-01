#pragma once

#include "asset_id.hpp"   // MakeCookedPath
#include "asset_meta.hpp"
#include "cooker.hpp"     // AssetTypeFromSourcePath
#include "asset_watcher.hpp"
#include "editor_theme.hpp"
#include "model_meta.hpp"
#include "nox_anim.hpp"   // NoxAnimHeader, NOX_NOTIFY_NAME_SIZE

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ── Import Settings dialog (glTF import, E5; notifies: Skeletal animation 5) ─
//
// What the Content Browser's "Import Settings..." opens, for:
//   - a model (.gltf / .glb): scale, tangents, import materials, and the
//     notifies of each animation clip it holds
//   - a texture file (.png, ...): usage, flip green
//   - a model's embedded texture ("<model>|<key>"): usage, flip green
//   - an environment map (.hdr): face size, prefilter samples, radiance clamp,
//     soften irradiance
// The current values are read from the .meta when the dialog opens (only
// reading: the watcher stays the only writer). Nothing changes until Apply,
// because a setting re-cooks the asset; Revert puts the fields back to what is
// on disk. Apply queues AssetWatcher::RequestModelSettings,
// RequestTextureSettings or RequestEnvironmentSettings; failures arrive as
// EVENT_ASSET_FILE_OP toasts.
//
// Notifies: one collapsible row per AnimationClip sub-asset, each notify a
// time (seconds, clamped to the cooked clip's length when it is known) and a
// name. Apply is disabled while a name is empty. Only clips whose notifies
// changed are sent, so notifies of clips no longer in the file are kept.
//
// Usage: Open(...) from anywhere in the frame, Draw(watcher) once per frame
// at window level.

class ImportSettingsPopup {
public:
    // path: a model file, a texture file, an embedded texture's
    // "<model>|<key>" or an environment file; name: what the title shows.
    // False (and nothing opens) if its settings can't be read.
    bool Open(const AssetWatcher* watcher, const std::string& path, const std::string& name) {
        if (!watcher) return false;
        std::string file, key;
        const bool  sub      = SplitSubAssetPath(path, &file, &key);
        const std::string meta = watcher->SourceRoot() + "/" + (sub ? file : path) + ".meta";

        AssetType type{};
        m_path = path;
        m_name = name;
        m_loadedClips.clear();
        if (sub) { // an embedded texture
            ModelMetaData data;
            if (ReadModelMeta(meta.c_str(), &data) != SubAssetReadResult::Ok) return false;
            const SubAssetEntry* entry = data.Find(key);
            if (!entry || entry->type != AssetType::Texture) return false;
            m_kind             = Kind::Texture;
            m_loadedUsage      = entry->usage;
            m_loadedFlipGreen  = entry->flipGreen;
        } else if (AssetTypeFromSourcePath(path.c_str(), &type) && type == AssetType::Model) {
            ModelMetaData data;
            switch (ReadModelMeta(meta.c_str(), &data)) {
                case SubAssetReadResult::Malformed: return false;
                case SubAssetReadResult::NotFound:  data = ModelMetaData{}; break;
                case SubAssetReadResult::Ok:
                case SubAssetReadResult::Absent:    break;
            }
            m_loadedModel = data.settings;
            m_kind        = Kind::Model;
            for (const SubAssetEntry& entry : data.subAssets) {
                if (entry.type != AssetType::AnimationClip) continue;
                ClipRow row;
                row.key      = entry.key;
                row.label    = !entry.label.empty()             ? entry.label
                               : entry.key.rfind("anim:", 0) == 0 ? entry.key.substr(5)
                                                                  : entry.key;
                row.duration = CookedDuration(watcher->CookedDir(), entry.id);
                if (const ClipSettings* clip = data.FindClip(entry.key)) row.notifies = clip->notifies;
                m_loadedClips.push_back(std::move(row));
            }
        } else if (type == AssetType::Texture) {
            AssetMeta textureMeta;
            if (ReadMeta(meta.c_str(), &textureMeta) != MetaReadResult::Ok) return false;
            m_kind            = Kind::Texture;
            m_loadedUsage     = textureMeta.usage;
            m_loadedFlipGreen = textureMeta.flipGreen;
        } else if (type == AssetType::Environment) {
            AssetMeta environmentMeta;
            if (ReadMeta(meta.c_str(), &environmentMeta) != MetaReadResult::Ok) return false;
            m_kind              = Kind::Environment;
            m_loadedEnvironment = EnvironmentImportSettings::From(environmentMeta);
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
        ImGui::SetNextWindowSize({460.f * nox::editor::GetDpiScale(), 0.f}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoResize)) return;

        ImGui::TextUnformatted(m_name.c_str());
        ImGui::TextDisabled("%s", m_path.c_str());
        ImGui::Separator();

        switch (m_kind) {
            case Kind::Model:
                DrawModelFields();
                DrawClips();
                break;
            case Kind::Texture:     DrawTextureFields(); break;
            case Kind::Environment: DrawEnvironmentFields(); break;
        }

        ImGui::Separator();
        const bool  changed     = Changed();
        const bool  valid       = Valid();
        const float buttonWidth = 110.f * nox::editor::GetDpiScale();
        ImGui::BeginDisabled(!changed || !valid || !watcher);
        if (ImGui::Button("Apply", {buttonWidth, 0.f}) && watcher) {
            switch (m_kind) {
                case Kind::Model:       watcher->RequestModelSettings(m_path, m_model, ChangedClips()); break;
                case Kind::Texture:     watcher->RequestTextureSettings(m_path, m_usage, m_flipGreen); break;
                case Kind::Environment: watcher->RequestEnvironmentSettings(m_path, m_environment); break;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!changed);
        if (ImGui::Button("Revert", {buttonWidth, 0.f})) Revert();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(changed ? "Cancel" : "Close", {buttonWidth, 0.f}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        if (!valid) {
            ImGui::TextColored({1.f, 0.45f, 0.4f, 1.f}, "%s",
                               m_kind == Kind::Environment ? "A setting is out of range." : "Every notify needs a name.");
        } else if (changed && m_kind == Kind::Model) {
            ImGui::TextDisabled("Apply re-cooks the whole model.");
        } else if (changed && m_kind == Kind::Environment) {
            ImGui::TextDisabled("Apply re-cooks the environment (a few seconds).");
        }
        ImGui::EndPopup();
    }

private:
    enum class Kind : uint8_t { Model, Texture, Environment };

    // One AnimationClip sub-asset and its notifies
    struct ClipRow {
        std::string             key;
        std::string             label;
        float                   duration = 0.f; // seconds; 0 when not cooked (yet)
        std::vector<ClipNotify> notifies;
    };

    // The cooked clip's length, from its .noxanim header; 0 if it can't be read
    static float CookedDuration(const std::string& cookedDir, const AssetID id) {
        char path[1024];
        if (!MakeCookedPath(path, sizeof(path), cookedDir.c_str(), id, AssetType::AnimationClip)) return 0.f;
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return 0.f;
        NoxAnimHeader header{};
        const bool    ok = fread(&header, sizeof(header), 1, f) == 1;
        fclose(f);
        return ok && header.magic == NOX_ANIM_MAGIC && std::isfinite(header.duration) ? header.duration : 0.f;
    }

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

    void DrawClips() {
        if (m_clips.empty()) return;
        ImGui::Separator();
        ImGui::TextUnformatted("Clips");
        Tooltip("Notifies: named moments in a clip, delivered to game code as EVENT_ANIMATION_NOTIFY\n"
                "when playback passes them. Compare with NoxNotifyHash(\"Hit\").");

        const float dpi = nox::editor::GetDpiScale();
        for (size_t c = 0; c < m_clips.size(); ++c) {
            ClipRow& clip = m_clips[c];
            ImGui::PushID(static_cast<int>(c));

            char header[192];
            if (clip.duration > 0.f)
                snprintf(header, sizeof(header), "%s  (%.2f s, %zu notifies)###clip", clip.label.c_str(),
                         static_cast<double>(clip.duration), clip.notifies.size());
            else
                snprintf(header, sizeof(header), "%s  (%zu notifies)###clip", clip.label.c_str(),
                         clip.notifies.size());

            if (ImGui::TreeNodeEx(header, ImGuiTreeNodeFlags_SpanAvailWidth)) {
                const float maxTime = clip.duration > 0.f ? clip.duration : 3600.f;
                size_t      remove  = clip.notifies.size(); // none
                for (size_t n = 0; n < clip.notifies.size(); ++n) {
                    ClipNotify& notify = clip.notifies[n];
                    ImGui::PushID(static_cast<int>(n));

                    ImGui::SetNextItemWidth(90.f * dpi);
                    ImGui::DragFloat("##time", &notify.time, 0.01f, 0.f, maxTime, "%.3f s",
                                     ImGuiSliderFlags_AlwaysClamp);
                    Tooltip("Seconds from the clip's start.");

                    ImGui::SameLine();
                    char name[NOX_NOTIFY_NAME_SIZE] = {};
                    std::memcpy(name, notify.name.data(), (std::min)(notify.name.size(), sizeof(name) - 1));
                    ImGui::SetNextItemWidth(-70.f * dpi);
                    if (ImGui::InputTextWithHint("##name", "name", name, sizeof(name))) notify.name = name;

                    ImGui::SameLine();
                    if (ImGui::SmallButton("Remove")) remove = n;
                    ImGui::PopID();
                }
                if (remove < clip.notifies.size())
                    clip.notifies.erase(clip.notifies.begin() + static_cast<std::ptrdiff_t>(remove));

                if (ImGui::SmallButton("Add notify")) {
                    ClipNotify notify;
                    notify.time = clip.notifies.empty() ? 0.f : clip.notifies.back().time;
                    notify.name = "Notify";
                    clip.notifies.push_back(std::move(notify));
                }
                if (clip.duration <= 0.f) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("not cooked yet: times past the end are clamped");
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }

    void DrawTextureFields() {
        const char* usages[] = {"Color (sRGB)", "Data (linear)", "Normal map"};
        int         current  = static_cast<int>(m_usage);
        if (ImGui::Combo("Usage", &current, usages, 3)) m_usage = static_cast<TextureUsage>(current);
        Tooltip("Color: base colour, emissive. Data: roughness, metallic, occlusion, masks. Normal: normal maps.");
        ImGui::Checkbox("Flip green", &m_flipGreen);
        Tooltip("For DirectX-style (-Y) normal maps; the engine and glTF expect +Y.");
    }

    void DrawEnvironmentFields() {
        // Face size: the powers of two in range, as a combo (no invalid value can be picked)
        char preview[32];
        snprintf(preview, sizeof(preview), "%u", m_environment.faceSize);
        if (ImGui::BeginCombo("Face size", preview)) {
            for (uint32_t size = ENV_META_MIN_FACE_SIZE; size <= ENV_META_MAX_FACE_SIZE; size *= 2) {
                char label[32];
                snprintf(label, sizeof(label), "%u", size);
                if (ImGui::Selectable(label, size == m_environment.faceSize)) m_environment.faceSize = size;
            }
            ImGui::EndCombo();
        }
        Tooltip("Pixels per cube face: how sharp the visible sky is. 512 suits a 2K HDRI.\n"
                "Each step up uses 4x the memory and cook time.");

        int samples = static_cast<int>(m_environment.sampleCount);
        if (ImGui::SliderInt("Prefilter samples", &samples, static_cast<int>(ENV_META_MIN_SAMPLE_COUNT),
                             static_cast<int>(ENV_META_MAX_SAMPLE_COUNT), "%d",
                             ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp))
            m_environment.sampleCount = static_cast<uint32_t>(samples);
        Tooltip("GGX samples per texel for the rough reflections.\n"
                "Raise it only if rough metals show noise; more is slower to cook.");

        float clamp = m_environment.clampRadiance;
        if (ImGui::DragFloat("Clamp radiance", &clamp, 1.f, 0.f, 100000.f, clamp > 0.f ? "%.1f" : "Off",
                             ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic) &&
            std::isfinite(clamp))
            m_environment.clampRadiance = (std::max)(clamp, 0.f);
        Tooltip("Caps the brightest pixels (the sun), keeping their colour. 0 = off.\n"
                "Lower it (try 64, then 20-30) if shiny surfaces sparkle or the scene is too bright.\n"
                "The directional light is what casts shadows, so a capped sun loses nothing there.");

        ImGui::Checkbox("Soften irradiance", &m_environment.softenIrradiance);
        Tooltip("Keeps the diffuse lighting from ringing (dark rings, negative light) around a strong sun.\n"
                "Leave it on unless the ambient looks too flat.");
    }

    void Revert() {
        m_model       = m_loadedModel;
        m_usage       = m_loadedUsage;
        m_flipGreen   = m_loadedFlipGreen;
        m_clips       = m_loadedClips;
        m_environment = m_loadedEnvironment;
    }

    // The clips whose notifies differ from the file, for the request
    [[nodiscard]] std::vector<ClipSettings> ChangedClips() const {
        std::vector<ClipSettings> changed;
        for (size_t c = 0; c < m_clips.size() && c < m_loadedClips.size(); ++c)
            if (!(m_clips[c].notifies == m_loadedClips[c].notifies))
                changed.push_back({m_clips[c].key, m_clips[c].notifies});
        return changed;
    }

    [[nodiscard]] bool Changed() const {
        switch (m_kind) {
            case Kind::Model:       return !(m_model == m_loadedModel) || !ChangedClips().empty();
            case Kind::Texture:     return m_usage != m_loadedUsage || m_flipGreen != m_loadedFlipGreen;
            case Kind::Environment: return !(m_environment == m_loadedEnvironment);
        }
        return false;
    }

    [[nodiscard]] bool Valid() const {
        if (m_kind == Kind::Environment) return m_environment.IsValid();
        for (const ClipRow& clip : m_clips)
            for (const ClipNotify& notify : clip.notifies)
                if (!IsValidClipNotify(notify)) return false;
        return true;
    }

    static void Tooltip(const char* text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    }

    std::string         m_path;
    std::string         m_name;
    Kind                m_kind     = Kind::Texture;
    bool                m_openNext = false;

    ModelImportSettings  m_loadedModel; // on disk when opened
    ModelImportSettings  m_model;       // being edited
    std::vector<ClipRow> m_loadedClips; // on disk when opened (model only)
    std::vector<ClipRow> m_clips;       // being edited
    TextureUsage         m_loadedUsage     = TextureUsage::Color;
    TextureUsage         m_usage           = TextureUsage::Color;
    bool                 m_loadedFlipGreen = false;
    bool                 m_flipGreen       = false;
    EnvironmentImportSettings m_loadedEnvironment; // on disk when opened (environment only)
    EnvironmentImportSettings m_environment;       // being edited
};itst