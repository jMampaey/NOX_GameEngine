#include "reflected_field_ui.hpp"
#include "panel_utils.hpp"
#include "asset_drag_drop.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <vector>

// ── reflected_field_ui.cpp (Phase 21, Step 4) ──────────────────────────────
// Moved out of InspectorPanel unchanged, so the Inspector and the settings
// window draw a reflected field with the same code.

namespace {
    const ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};
}

namespace ReflectedFieldUI {

std::string AssetName(const AssetID& id, const AssetDatabase* assets) {
    if (assets)
        if (const AssetRecord* record = assets->Find(id)) return AssetDatabase::DisplayName(*record);

    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "...";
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
    }

    ImGui::EndDisabled();
    if (field.tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", field.tooltip);
    return changed && !readOnly;
}

} // namespace ReflectedFieldUI
