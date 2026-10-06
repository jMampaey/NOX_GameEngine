#include "inspector_panel.hpp"
#include "panel_utils.hpp"
#include "math.hpp"
#include "component_edit.hpp"
#include "component_extensions.hpp"
#include <imgui.h>
#include <imgui_internal.h> // ImGui::GetActiveID: one undo step per widget drag

#include <algorithm>
#include <cstring>
#include <vector>

namespace {
    const ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};
    const ImVec4 kError   = {1.00f, 0.40f, 0.40f, 1.f};
}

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

        // Engine components (nox.*) first, then game components — every
        // section drawn from reflection (Phase 17)
        DrawComponentSections(selected, ComponentOwner::Engine);
        DrawComponentSections(selected, ComponentOwner::Game);
        DrawUnresolvedComponents(selected);
        DrawAddComponent(selected);
    }

    // The widget being dragged was released (or another one took over): the
    // merged step is complete
    if (m_mergeId != 0 && ImGui::GetActiveID() != m_mergeId) {
        if (m_commands) m_commands->EndMerge();
        m_mergeId = 0;
    }

    ImGui::End();
}

// ── Generic components (Phase 17, Step 4b) ────────────────────────────────

void InspectorPanel::DrawComponentSections(const EntityID selected, const ComponentOwner owner) {
    if (m_rejected.entity != selected) m_rejected = {};

    const ComponentRegistry* registry = m_scene->GetComponentRegistry();
    if (!registry) return;

    const uint32_t typeCount = m_scene->GetComponentTypes(selected, nullptr, 0);
    std::vector<ComponentTypeID> types(typeCount);
    if (typeCount > 0) m_scene->GetComponentTypes(selected, types.data(), typeCount);

    for (const ComponentTypeID type : types) {
        if (!registry->IsOwnedBy(type, owner)) continue;
        const ComponentInfo* info = registry->Find(type);
        void* live = info ? m_scene->GetComponentData(selected, type, info->size) : nullptr;
        if (!info || !live) continue; // only mid-reload: the type isn't described right now

        const ComponentExtension* extension = FindComponentExtension(info->name);
        const bool playing = m_play && !m_play->IsEditing();
        const bool locked  = playing && extension && !extension->editableWhilePlaying;

        ImGui::Spacing();
        ImGui::PushID(info->name);

        // A null p_visible draws no close button: required components can't be removed
        bool keep = true;
        bool* closable = extension && extension->required ? nullptr : &keep;
        if (ImGui::CollapsingHeader(info->name, closable, ImGuiTreeNodeFlags_DefaultOpen)) {
            // Widgets edit a copy; Commit validates it before it reaches the scene
            m_scratch.assign(static_cast<const unsigned char*>(live),
                             static_cast<const unsigned char*>(live) + info->size);

            bool changed = false;
            ImGui::BeginDisabled(locked);
            for (uint32_t i = 0; i < info->fieldCount; ++i) {
                const FieldInfo& field = info->fields[i];
                if ((field.flags & FieldFlags::Hidden) || !IsFieldActive(field, m_scratch.data())) continue;

                ImGui::PushID(static_cast<int>(i));
                changed |= DrawField(field, FieldPtr(field, m_scratch.data()));
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if (locked) ImGui::TextDisabled("Stop playing to change this component");

            if (changed) {
                // A widget still held down (drag, slider, text field): every
                // frame of it folds into one undo step
                if (const ImGuiID active = ImGui::GetActiveID(); active != 0 && m_commands) {
                    m_commands->BeginMerge(active);
                    m_mergeId = active;
                }
                ValidationError error;
                const bool applied = m_commands
                    ? m_commands->SetComponent(selected, *info, m_scratch.data(), error)
                    : ComponentEdit::Commit(*m_scene, selected, *info, m_scratch.data(), error);
                if (applied) {
                    if (m_rejected.type == type) m_rejected = {};
                    if (extension && extension->onEdited) extension->onEdited(ExtensionContext(), selected);
                    if (!m_commands) MarkDirty(); // EditorCommands::onChanged does it otherwise
                } else {
                    m_rejected = {selected, type, error.message};
                }
            }

            if (m_rejected.entity == selected && m_rejected.type == type) {
                ImGui::PushTextWrapPos(0.f);
                ImGui::TextColored(kError, "Not applied: %s", m_rejected.message.c_str());
                ImGui::PopTextWrapPos();
            }

            if (extension && extension->drawAfter) extension->drawAfter(ExtensionContext(), selected);
        }

        ImGui::PopID();

        if (!keep && !locked) { // the header's close button
            if (m_commands) {
                m_commands->RemoveComponent(selected, type);
            } else {
                m_scene->RemoveComponent(selected, type);
                MarkDirty();
            }
            if (m_rejected.type == type) m_rejected = {};
        }
    }

}

void InspectorPanel::DrawAddComponent(const EntityID selected) {
    ImGui::Spacing();
    ImGui::Separator();
    if (!m_scene->GetComponentRegistry()) return;

    std::vector<const ComponentInfo*> addable = ComponentEdit::Addable(*m_scene, selected);
    // Not offered: required components (every entity already has them), and
    // while playing, components that can't be changed in Play mode
    const bool playing = m_play && !m_play->IsEditing();
    std::erase_if(addable, [playing](const ComponentInfo* info) {
        const ComponentExtension* extension = FindComponentExtension(info->name);
        return extension && (extension->required || (playing && !extension->editableWhilePlaying));
    });
    ImGui::BeginDisabled(addable.empty());
    if (ImGui::Button("Add Component")) ImGui::OpenPopup("AddComponentPopup");
    ImGui::EndDisabled();
    if (addable.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The entity already has every registered component");

    if (ImGui::BeginPopup("AddComponentPopup")) {
        for (const ComponentInfo* info : addable) {
            if (ImGui::Selectable(info->name)) {
                const bool added = m_commands ? m_commands->AddComponent(selected, *info)
                                              : m_scene->AddComponent(selected, *info) != nullptr;
                if (added) {
                    // The hook's change (e.g. a second camera made non-primary)
                    // is part of the add: undo removes it all, and redo puts
                    // back the value the component had when it was undone
                    if (const ComponentExtension* extension = FindComponentExtension(info->name);
                        extension && extension->onAdded)
                        extension->onAdded(ExtensionContext(), selected);
                }
                if (!m_commands) MarkDirty();
            }
        }
        ImGui::EndPopup();
    }
}

void InspectorPanel::DrawUnresolvedComponents(const EntityID selected) {
    const uint32_t count = m_scene->GetUnresolvedComponentCount(selected);
    for (uint32_t i = 0; i < count; ++i) {
        const char* name = nullptr;
        const char* json = nullptr;
        if (!m_scene->GetUnresolvedComponent(selected, i, &name, &json)) continue;

        ImGui::Spacing();
        ImGui::PushID("unresolved");
        ImGui::PushID(name);

        // Copy: removing the entry invalidates the pointer
        const std::string label = std::string(name) + " (not registered)";
        bool keep = true;
        if (ImGui::CollapsingHeader(label.c_str(), &keep)) {
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(kWarning, "No loaded code describes this component. Its data is kept and saved "
                                         "unchanged, and becomes editable once a build registers it again.");
            ImGui::TextDisabled("%s", json);
            ImGui::PopTextWrapPos();
        }

        ImGui::PopID();
        ImGui::PopID();

        if (!keep) {
            const std::string removed = name;
            if (m_commands) {
                m_commands->RemoveUnresolvedComponent(selected, removed.c_str());
            } else {
                m_scene->SetUnresolvedComponent(selected, removed.c_str(), nullptr);
                MarkDirty();
            }
            break; // the list changed under us; the rest is drawn next frame
        }
    }
}

bool InspectorPanel::DrawField(const FieldInfo& field, void* fieldData) const {
    const char* label   = field.name;
    const bool readOnly = (field.flags & FieldFlags::ReadOnly) != 0;
    const bool angle    = (field.flags & FieldFlags::Angle) != 0;
    const bool color    = (field.flags & FieldFlags::Color) != 0;
    const float minV    = field.hasRange ? field.rangeMin : 0.f;
    const float maxV    = field.hasRange ? field.rangeMax : 0.f;
    // A drag with min == max == 0 is unbounded in ImGui; with a range, never leave it
    const ImGuiSliderFlags clamp = field.hasRange ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
    const char* floatFormat = angle ? "%.1f deg" : "%.3f";

    bool changed = false;
    ImGui::BeginDisabled(readOnly);

    switch (field.type) {
        case FieldType::Bool:
            changed = ImGui::Checkbox(label, static_cast<bool*>(fieldData));
            break;

        case FieldType::Int32: {
            auto* v = static_cast<int32_t*>(fieldData);
            changed = field.hasRange
                ? ImGui::SliderInt(label, v, static_cast<int>(minV), static_cast<int>(maxV), "%d", clamp)
                : ImGui::DragInt(label, v);
            break;
        }

        case FieldType::UInt32: {
            auto* v = static_cast<uint32_t*>(fieldData);
            if (color) {
                float rgba[4];
                PanelUtils::UnpackTint(*v, rgba);
                if (ImGui::ColorEdit4(label, rgba)) {
                    *v      = PanelUtils::PackTint(rgba);
                    changed = true;
                }
                break;
            }
            const uint32_t lo = static_cast<uint32_t>(minV), hi = static_cast<uint32_t>(maxV);
            changed = ImGui::DragScalar(label, ImGuiDataType_U32, v, 1.f, field.hasRange ? &lo : nullptr,
                                        field.hasRange ? &hi : nullptr, "%u", clamp);
            break;
        }

        case FieldType::Float: {
            auto* v = static_cast<float*>(fieldData);
            changed = field.hasRange ? ImGui::SliderFloat(label, v, minV, maxV, floatFormat, clamp)
                                     : ImGui::DragFloat(label, v, angle ? 0.25f : 0.05f, 0.f, 0.f, floatFormat);
            break;
        }

        case FieldType::Vec3:
            changed = ImGui::DragFloat3(label, static_cast<float*>(fieldData), angle ? 0.25f : 0.05f, minV, maxV,
                                        floatFormat, clamp);
            break;

        case FieldType::Vec4:
            changed = color ? ImGui::ColorEdit4(label, static_cast<float*>(fieldData))
                            : ImGui::DragFloat4(label, static_cast<float*>(fieldData), 0.05f, minV, maxV, "%.3f",
                                                clamp);
            break;

        case FieldType::AssetID: {
            auto* id = static_cast<AssetID*>(fieldData);
            const std::string preview = id->IsValid() ? AssetName(*id) : "(none)";

            // Without an asset kind there is no list to pick from
            if (!field.hasAssetType || !m_assetDatabase) {
                ImGui::LabelText(label, "%s", preview.c_str());
                break;
            }
            const bool comboOpen = ImGui::BeginCombo(label, preview.c_str());

            // Drop from the Content Browser (Phase 18, Step 4): exactly one
            // asset of this field's type; anything else shows as refused.
            // Only on the closed combo — an open one has already begun its
            // popup window. The caller commits the change like any edit.
            if (!comboOpen && !readOnly) {
                const AssetType wanted = field.assetType;
                if (AssetDragPayload drop;
                    PanelUtils::AssetDropTarget(
                        [wanted](const AssetDragPayload& p) { return AssetDragDrop::AcceptsField(p, wanted, nullptr); },
                        &drop) &&
                    AssetDragDrop::AcceptsField(drop, wanted, id)) {
                    changed = true;
                    RequestAsset(wanted, *id);
                }
            }

            if (comboOpen) {
                if (ImGui::Selectable("(none)", !id->IsValid())) {
                    *id     = INVALID_ASSET;
                    changed = true;
                }
                std::vector<const AssetRecord*> assets;
                m_assetDatabase->ForEach(field.assetType, [&](const AssetRecord& r) { assets.push_back(&r); });
                std::sort(assets.begin(), assets.end(),
                          [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });
                for (size_t i = 0; i < assets.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
                    if (ImGui::Selectable(AssetDatabase::DisplayName(*assets[i]).c_str(), assets[i]->id == *id)) {
                        *id     = assets[i]->id;
                        changed = true;
                        // Loaded at the next FlushPending (a material brings its texture)
                        RequestAsset(field.assetType, *id);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", assets[i]->sourcePath.c_str());
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (id->IsValid() && !m_assetDatabase->Find(*id))
                ImGui::TextColored(kWarning, "Asset %s no longer exists", AssetName(*id).c_str());
            break;
        }

        case FieldType::Enum: {
            const EnumInfo& info = *field.enumInfo;
            uint32_t value = 0;
            std::memcpy(&value, fieldData, info.size); // little-endian: low bytes first
            const char* preview = value < info.count ? info.names[value] : "?";
            if (ImGui::BeginCombo(label, preview)) {
                for (uint32_t i = 0; i < info.count; ++i) {
                    if (ImGui::Selectable(info.names[i], i == value) && i != value) {
                        std::memcpy(fieldData, &i, info.size);
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            break;
        }

        case FieldType::FixedString:
            changed = ImGui::InputText(label, static_cast<char*>(fieldData), field.size);
            break;
    }

    ImGui::EndDisabled();
    if (field.tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", field.tooltip);
    return changed && !readOnly;
}

ComponentExtensionContext InspectorPanel::ExtensionContext() const {
    ComponentExtensionContext ctx;
    ctx.scene     = m_scene;
    ctx.play      = m_play;
    ctx.materials = m_materialRegistry;
    ctx.assets    = m_assetDatabase;
    return ctx;
}

std::string InspectorPanel::AssetName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);

    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "...";
}