#include "collision_matrix_editor.hpp"

#include <imgui.h>

namespace {
    // In CollisionLayer order
    constexpr const char* kLayerNames[COLLISION_LAYER_COUNT] = {"World", "Dynamic", "Character", "Enemy", "Trigger"};
} // namespace

namespace CollisionMatrixEditor {

    bool Draw(ProjectCollisionSettings& collision) {
        bool changed = false;

        ImGui::TextWrapped("Ticked: bodies on the two layers collide. Unticked: they pass through each other. "
                           "Queries (ray and shape casts) aren't affected; they choose their layers themselves.");
        ImGui::Spacing();

        constexpr ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit |
                                          ImGuiTableFlags_NoHostExtendX;
        if (!ImGui::BeginTable("##collision_matrix", COLLISION_LAYER_COUNT + 1, flags)) return false;

        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        for (const char* name : kLayerNames) ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();

        for (uint32_t row = 0; row < COLLISION_LAYER_COUNT; ++row) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(kLayerNames[row]);

            for (uint32_t column = 0; column < COLLISION_LAYER_COUNT; ++column) {
                ImGui::TableSetColumnIndex(static_cast<int>(column) + 1);
                if (column < row) continue; // the mirrored half: the cell above already holds it

                const auto a    = static_cast<CollisionLayer>(row);
                const auto b    = static_cast<CollisionLayer>(column);
                bool*      pair = ProjectSettings::CollisionPair(collision, a, b);
                if (!pair) continue;

                ImGui::PushID(static_cast<int>(row * COLLISION_LAYER_COUNT + column));
                changed |= ImGui::Checkbox("##pair", pair);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s and %s %s", kLayerNames[row], kLayerNames[column],
                                      *pair ? "collide" : "pass through each other");
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
        return changed;
    }

} // namespace CollisionMatrixEditor