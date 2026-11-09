#pragma once

#include <imgui.h>

#include "view_mode.hpp"

// ── view_mode_combo.hpp ────────────────────────────────────────────────────
// The view mode dropdown (Lit, Base Colour, Lighting Only, Normals,
// Roughness, Metallic, Ambient Occlusion, Shadow Cascades) in the Scene and
// Game view toolbars. Each view has its own mode: the panel keeps it and
// hands it to the renderer after BeginView (IRenderer::SetViewMode).
//
// Meant for PlayToolbar's `trailing` controls: Width() is what to reserve.

namespace ViewModeCombo {

    // The combo's width: wide enough for the longest label, and the arrow
    inline float Width() {
        const ImGuiStyle& style = ImGui::GetStyle();
        float             label = 0.f;
        for (uint32_t i = 0; i < kViewModeCount; ++i) {
            const float w = ImGui::CalcTextSize(ViewModeLabel(static_cast<ViewMode>(i))).x;
            label         = w > label ? w : label;
        }
        return label + style.FramePadding.x * 2.f + ImGui::GetFrameHeight();
    }

    // Draws the dropdown; true when the user picked another mode.
    // `id` keeps the Scene and Game views' combos apart ("##SceneViewMode").
    inline bool Draw(const char* id, ViewMode* mode) {
        if (!mode) return false;
        bool changed = false;
        ImGui::SetNextItemWidth(Width());
        if (ImGui::BeginCombo(id, ViewModeLabel(*mode))) {
            for (uint32_t i = 0; i < kViewModeCount; ++i) {
                const ViewMode option   = static_cast<ViewMode>(i);
                const bool     selected = option == *mode;
                // The material channels, then the renderer debug modes, after a separator
                if (option == ViewMode::Roughness || option == ViewMode::ShadowCascades) ImGui::Separator();
                if (ImGui::Selectable(ViewModeLabel(option), selected) && !selected) {
                    *mode   = option;
                    changed = true;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("View mode\n"
                              "Lit: the normal image\n"
                              "Base Colour: surface colours only (texture, vertex colour, tint)\n"
                              "Lighting Only: the lights on a white surface\n"
                              "Normals: world-space normals, normal maps included\n"
                              "Roughness / Metallic / Ambient Occlusion: the material value as grey\n"
                              "(black 0, white 1)\n"
                              "Shadow Cascades: which cascade covers each pixel (red, green, blue,\n"
                              "yellow; grey: no shadows), darker where it is in shadow");
        return changed;
    }

} // namespace ViewModeCombo