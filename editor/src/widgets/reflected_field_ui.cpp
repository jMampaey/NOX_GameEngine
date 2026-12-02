#include "reflected_field_ui.hpp"
#include "panel_utils.hpp"
#include "asset_drag_drop.hpp"
#include "entity_drag_drop.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <vector>

// ── reflected_field_ui.cpp (Phase 21, Step 4) ──────────────────────────────
// Moved out of InspectorPanel unchanged, so the Inspector and the settings
// window draw a reflected field with the same code.

namespace {
    const ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};

    std::string ShortUUID(const AssetID& id) {
        char uuid[AssetID::kStringSize];
        id.ToString(uuid, sizeof(uuid));
        return std::string(uuid, 8) + "...";
    }

    // The EntityRef field (Phase 29):
    //   [ Player          x ] [<]  target
    // The box shows the entity's name and takes an entity dropped from the
    // Scene Tree; double-clicking it selects the entity in the Scene Tree, and
    // the x inside it clears the field. [<] puts the Scene Tree's selection in
    // the field (lock the Inspector to pick an entity without losing this one).
    // True if the value changed.
    bool DrawEntityField(const char* label, const char* tooltip, EntityUUID* id,
                         const ReflectedFieldUI::FieldContext& context) {
        IScene*           scene   = context.scene;
        const std::string preview = id->IsValid() ? ReflectedFieldUI::EntityName(*id, scene) : "(none)";
        if (!scene) {
            ImGui::LabelText(label, "%s", preview.c_str());
            return false;
        }

        const EntityUUID selfUUID = context.self != INVALID_ENTITY ? scene->GetEntityUUID(context.self)
                                                                   : INVALID_ENTITY_UUID;
        const EntityID   target   = id->IsValid() ? scene->FindEntityByUUID(*id) : INVALID_ENTITY;
        const EntityID   selection =
            context.selection != INVALID_ENTITY && context.selection != context.self ? context.selection
                                                                                     : INVALID_ENTITY;

        const ImGuiStyle& style   = ImGui::GetStyle();
        const float       button  = ImGui::GetFrameHeight();
        const float       width   = ImGui::CalcItemWidth();
        const float       boxW    = std::max(button * 2.f, width - (button + style.ItemInnerSpacing.x));
        bool              changed = false;

        ImGui::PushID(label);
        ImGui::BeginGroup();

        // ── The box: name, drop target, clear cross ──
        ImGui::PushStyleColor(ImGuiCol_Button, style.Colors[ImGuiCol_FrameBg]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, style.Colors[ImGuiCol_FrameBgHovered]);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, style.Colors[ImGuiCol_FrameBgActive]);
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.f, 0.5f));
        if (!id->IsValid()) ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
        const bool boxClicked = ImGui::Button(preview.c_str(), ImVec2(boxW, 0.f));
        if (!id->IsValid()) ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);

        const ImVec2 boxMin = ImGui::GetItemRectMin();
        const ImVec2 boxMax = ImGui::GetItemRectMax();
        const bool   boxHovered = ImGui::IsItemHovered();

        // The cross, drawn inside the box's right end (not an item of its own:
        // ImGui items can't overlap without SetNextItemAllowOverlap)
        bool crossHovered = false;
        if (id->IsValid()) {
            const float  size   = button * 0.5f;
            const ImVec2 centre = ImVec2(boxMax.x - button * 0.5f, (boxMin.y + boxMax.y) * 0.5f);
            const ImVec2 min    = ImVec2(centre.x - size * 0.5f, centre.y - size * 0.5f);
            const ImVec2 max    = ImVec2(centre.x + size * 0.5f, centre.y + size * 0.5f);
            crossHovered        = boxHovered && ImGui::IsMouseHoveringRect(ImVec2(centre.x - button * 0.5f, boxMin.y),
                                                                           ImVec2(boxMax.x, boxMax.y));
            const ImU32 color = ImGui::GetColorU32(crossHovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
            ImDrawList* draw  = ImGui::GetWindowDrawList();
            draw->AddLine(min, max, color, 1.5f);
            draw->AddLine(ImVec2(min.x, max.y), ImVec2(max.x, min.y), color, 1.5f);
        }

        if (boxClicked) {
            if (crossHovered) {
                *id     = INVALID_ENTITY_UUID;
                changed = true;
            }
        }
        // Double-click the name: select the entity in the Scene Tree
        if (boxHovered && !crossHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
            target != INVALID_ENTITY && context.selectEntity)
            context.selectEntity(target);

        if (crossHovered) {
            ImGui::SetTooltip("Remove %s from this field", preview.c_str());
        } else if (boxHovered) {
            if (target != INVALID_ENTITY)
                ImGui::SetTooltip("Double-click to select %s in the Scene Tree\n"
                                  "Drag another entity here from the Scene Tree to replace it",
                                  preview.c_str());
            else
                ImGui::SetTooltip("Drag an entity here from the Scene Tree");
        }

        // An entity dropped from the Scene Tree
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEntityPayloadType);
                payload && payload->DataSize == sizeof(EntityDragPayload)) {
                EntityDragPayload drop;
                std::memcpy(&drop, payload->Data, sizeof(drop));
                if (drop.uuid.IsValid() && drop.uuid != selfUUID && drop.uuid != *id) {
                    *id     = drop.uuid;
                    changed = true;
                }
            }
            ImGui::EndDragDropTarget();
        }

        // ── Use the Scene Tree's selection ──
        ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
        const EntityUUID selectionUUID =
            selection != INVALID_ENTITY ? scene->GetEntityUUID(selection) : INVALID_ENTITY_UUID;
        ImGui::BeginDisabled(!selectionUUID.IsValid() || selectionUUID == *id);
        if (ImGui::ArrowButton("##use", ImGuiDir_Left)) {
            *id     = selectionUUID;
            changed = true;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Use the entity selected in the Scene Tree\n(lock the Inspector first to keep this one)");

        ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
        ImGui::TextUnformatted(label);
        // The field's own tooltip on its label only: on the whole group it
        // would replace the box's and the cross's tooltips
        if (tooltip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
        ImGui::EndGroup();
        ImGui::PopID();

        if (id->IsValid() && target == INVALID_ENTITY)
            ImGui::TextColored(kWarning, "Entity %s is not in the scene", preview.c_str());
        return changed;
    }
} // namespace

namespace ReflectedFieldUI {

std::string AssetName(const AssetID& id, const AssetDatabase* assets) {
    if (assets)
        if (const AssetRecord* record = assets->Find(id)) return AssetDatabase::DisplayName(*record);
    return ShortUUID(id);
}

std::string EntityName(const EntityUUID& id, IScene* scene) {
    if (scene) {
        if (const EntityID entity = scene->FindEntityByUUID(id); entity != INVALID_ENTITY) {
            char name[64] = {};
            scene->GetEntityName(entity, name, sizeof(name));
            return name;
        }
    }
    return ShortUUID({id.hi, id.lo});
}

bool DrawField(const FieldInfo& field, void* fieldData, const FieldContext& context) {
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
            const std::string preview = id->IsValid() ? AssetName(*id, context.assets) : "(none)";

            // Without an asset kind there is no list to pick from
            if (!field.hasAssetType || !context.assets) {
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
                    if (context.requestAsset) context.requestAsset(wanted, *id);
                }
            }

            if (comboOpen) {
                if (ImGui::Selectable("(none)", !id->IsValid())) {
                    *id     = INVALID_ASSET;
                    changed = true;
                }
                std::vector<const AssetRecord*> assets;
                context.assets->ForEach(field.assetType, [&](const AssetRecord& r) { assets.push_back(&r); });
                std::sort(assets.begin(), assets.end(),
                          [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });
                for (size_t i = 0; i < assets.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
                    if (ImGui::Selectable(AssetDatabase::DisplayName(*assets[i]).c_str(), assets[i]->id == *id)) {
                        *id     = assets[i]->id;
                        changed = true;
                        // Loaded at the next FlushPending (a material brings its texture)
                        if (context.requestAsset) context.requestAsset(field.assetType, *id);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", assets[i]->sourcePath.c_str());
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (id->IsValid() && !context.assets->Find(*id))
                ImGui::TextColored(kWarning, "Asset %s no longer exists", AssetName(*id, context.assets).c_str());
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

        case FieldType::EntityRef:
            changed = DrawEntityField(label, field.tooltip, static_cast<EntityUUID*>(fieldData), context);
            break;
    }

    ImGui::EndDisabled();
    // An entity field shows its tooltip itself (the last item here is its whole group)
    if (field.tooltip && field.type != FieldType::EntityRef &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", field.tooltip);
    return changed && !readOnly;
}

} // namespace ReflectedFieldUI