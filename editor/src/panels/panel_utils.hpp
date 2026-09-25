#pragma once

#include <imgui.h>
#include <cstdint>

// ── panel_utils.hpp ────────────────────────────────────────────────────────
// Small helpers shared by editor panels. Editor-only (depends on ImGui), so it
// lives next to the panels rather than in shared/include/.

namespace PanelUtils {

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