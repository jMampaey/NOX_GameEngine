#include "inspector_panel.hpp"
#include "panel_utils.hpp"
#include "math.hpp"
#include "component_edit.hpp"
#include "component_extensions.hpp"
#include "editor_icons.hpp"
#include "editor_theme.hpp"
#include "reflected_field_ui.hpp"
#include <imgui.h>
#include <imgui_internal.h> // ImGui::GetActiveID: one undo step per widget drag

#include <algorithm>
#include <cstring>
#include <format>
#include <vector>

namespace {
    const ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};
    const ImVec4 kError   = {1.00f, 0.40f, 0.40f, 1.f};

    // "<icon>  text", or plain text without the icon font. The ID after "###"
    // stays the same either way, so a header keeps its open/closed state.
    std::string IconLabel(const char* icon, const char* text, const char* id) {
        if (nox::editor::IconsLoaded()) return std::format("{}  {}###{}", icon, text, id);
        return std::format("{}###{}", text, id);
    }
}

void InspectorPanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    const EntityID selected = Shown();

    if (!m_scene || selected == INVALID_ENTITY) {
        ImGui::TextDisabled("Nothing selected");
    } else {
        // Multi-select: the Inspector shows the primary (the entity clicked
        // last); editing every selected entity at once comes later
        if (const size_t count = m_treePanel ? m_treePanel->SelectionCount() : 0; !m_locked && count > 1)
            ImGui::TextDisabled("%zu entities selected - showing the last one clicked", count);

        char name[64];
        m_scene->GetEntityName(selected, name, sizeof(name));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);

        // Lock, on the right of the name
        const char* lockLabel = m_locked ? "Locked" : "Lock";
        const float lockWidth = ImGui::CalcTextSize(lockLabel).x + ImGui::GetStyle().FramePadding.x * 2.f;
        ImGui::SameLine();
        if (const float room = ImGui::GetContentRegionAvail().x; room > lockWidth)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - lockWidth);
        // Read once: the click flips m_locked, and the pop must match the push
        const bool wasLocked = m_locked;
        if (wasLocked) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        const bool toggled = ImGui::Button(lockLabel);
        if (wasLocked) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(wasLocked ? "Follow the Scene Tree's selection again"
                                        : "Keep showing this entity while you select others\n"
                                          "(to drag or pick one into an entity field)");
        if (toggled) {
            m_locked       = !wasLocked;
            m_lockedEntity = m_locked ? m_scene->GetEntityUUID(selected) : INVALID_ENTITY_UUID;
        }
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

        // A null p_visible draws no close button: required components can't be removed.
        // The header shows the component's icon (.Icon() in its NOX_META).
        bool keep = true;
        bool* closable = extension && extension->required ? nullptr : &keep;
        const std::string header = IconLabel(nox::editor::EditorIcons::ForComponent(info), info->name, "header");
        if (ImGui::CollapsingHeader(header.c_str(), closable, ImGuiTreeNodeFlags_DefaultOpen)) {
            // Widgets edit a copy; Commit validates it before it reaches the scene
            m_scratch.assign(static_cast<const unsigned char*>(live),
                             static_cast<const unsigned char*>(live) + info->size);

            bool changed = false;
            ImGui::BeginDisabled(locked);
            for (uint32_t i = 0; i < info->fieldCount; ++i) {
                const FieldInfo& field = info->fields[i];
                if ((field.flags & FieldFlags::Hidden) || !IsFieldActive(field, m_scratch.data())) continue;

                ImGui::PushID(static_cast<int>(i));
                changed |= DrawField(field, FieldPtr(field, m_scratch.data()), selected);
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
    if (ImGui::Button(IconLabel(nox::editor::EditorIcons::Add, "Add Component", "add_component").c_str()))
        ImGui::OpenPopup("AddComponentPopup");
    ImGui::EndDisabled();
    if (addable.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The entity already has every registered component");

    if (ImGui::BeginPopup("AddComponentPopup")) {
        for (const ComponentInfo* info : addable) {
            const std::string item = IconLabel(nox::editor::EditorIcons::ForComponent(info), info->name, info->name);
            if (ImGui::Selectable(item.c_str())) {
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

EntityID InspectorPanel::Shown() {
    const EntityID selection = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;
    if (!m_locked || !m_scene) return selection;

    // The locked entity was deleted (or the scene changed): back to the selection
    const EntityID locked = m_scene->FindEntityByUUID(m_lockedEntity);
    if (locked == INVALID_ENTITY) {
        m_locked       = false;
        m_lockedEntity = INVALID_ENTITY_UUID;
        return selection;
    }
    return locked;
}

bool InspectorPanel::DrawField(const FieldInfo& field, void* fieldData, const EntityID selected) const {
    ReflectedFieldUI::FieldContext context;
    context.assets       = m_assetDatabase;
    context.requestAsset = [this](const AssetType type, const AssetID& id) { RequestAsset(type, id); };
    context.scene        = m_scene;   // EntityRef fields (Phase 29)
    context.self         = selected;
    context.selection    = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;
    context.selectEntity = [tree = m_treePanel](const EntityID entity) {
        if (tree) tree->SetSelected(entity);
    };
    return ReflectedFieldUI::DrawField(field, fieldData, context);
}

ComponentExtensionContext InspectorPanel::ExtensionContext() const {
    ComponentExtensionContext ctx;
    ctx.scene     = m_scene;
    ctx.play      = m_play;
    ctx.materials = m_materialRegistry;
    ctx.assets    = m_assetDatabase;
    ctx.environments = m_environments;
    return ctx;
}

std::string InspectorPanel::AssetName(const AssetID& id) const {
    return ReflectedFieldUI::AssetName(id, m_assetDatabase);
}