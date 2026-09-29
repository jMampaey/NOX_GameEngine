#pragma once

#include <imgui.h>
#include <cstdint>

// ── panel_utils.hpp ────────────────────────────────────────────────────────
// Small helpers shared by editor panels. Editor-only (depends on ImGui), so it
// lives next to the panels rather than in shared/include/.

namespace PanelUtils {

    // ── Letterboxed views ──────────────────────────────────────────────────
    // The Scene and Game views always show this aspect ratio. A panel with a
    // different shape gets black bars top/bottom (too tall) or left/right
    // (too wide), like a game running in a window of another shape.
    inline constexpr float kViewAspect = 16.f / 9.f;

    struct ViewRect {
        ImVec2 offset; // from the region's top-left to the image's top-left
        ImVec2 size;   // image size in whole pixels, at least 1x1
    };

    // The largest `aspect` rectangle that fits in `available`, centred.
    // Whole pixels, so the render target maps 1:1 to screen pixels (no blur).
    inline ViewRect FitAspect(const ImVec2 available, const float aspect = kViewAspect) {
        const float w = available.x > 1.f ? available.x : 1.f;
        const float h = available.y > 1.f ? available.y : 1.f;

        ImVec2 size = (w / h > aspect) ? ImVec2(h * aspect, h)  // too wide: bars left/right
                                       : ImVec2(w, w / aspect); // too tall: bars top/bottom
        size.x = size.x >= 1.f ? static_cast<float>(static_cast<int>(size.x)) : 1.f;
        size.y = size.y >= 1.f ? static_cast<float>(static_cast<int>(size.y)) : 1.f;

        const ImVec2 offset(static_cast<float>(static_cast<int>((w - size.x) * 0.5f)),
                            static_cast<float>(static_cast<int>((h - size.y) * 0.5f)));
        return {offset, size};
    }

    // Fills the current window's remaining content region with the bar colour
    // and moves the cursor to where the letterboxed image goes. Call right
    // before ImGui::Image(texture, rect.size).
    inline ViewRect BeginLetterbox(const float aspect = kViewAspect) {
        const ImVec2   available = ImGui::GetContentRegionAvail();
        const ImVec2   cursor    = ImGui::GetCursorPos();
        const ImVec2   screen    = ImGui::GetCursorScreenPos();
        const ViewRect rect      = FitAspect(available, aspect);

        ImGui::GetWindowDrawList()->AddRectFilled(screen, ImVec2(screen.x + available.x, screen.y + available.y),
                                                  IM_COL32(0, 0, 0, 255));
        ImGui::SetCursorPos(ImVec2(cursor.x + rect.offset.x, cursor.y + rect.offset.y));
        return rect;
    }

    // Strips directories from a registry path for display
    // ("assets/grid.noxtex" → "grid.noxtex")
    inline const char* FileName(const char* path) {
        const char* name = path;
        for (const char* p = path; *p; ++p)
            if (*p == '/' || *p == '\\') name = p + 1;
        return name;
    }

    // Packed tints use ImGui's IM_COL32 byte layout (R in the low byte, same as
    // Math::PackRGBA), so ImGui's own converters round-trip them without drift.
    inline void UnpackTint(const uint32_t tint, float out[4]) {
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(tint);
        out[0] = c.x; out[1] = c.y; out[2] = c.z; out[3] = c.w;
    }

    inline uint32_t PackTint(const float c[4]) {
        return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], c[3]));
    }

}