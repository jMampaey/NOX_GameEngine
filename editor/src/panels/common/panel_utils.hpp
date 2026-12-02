#pragma once

#include "asset_drag_drop.hpp"
#include "editor_theme.hpp"
#include "math.hpp"

#include <imgui.h>
#include <cstdint>
#include <cstring>

// ── panel_utils.hpp ────────────────────────────────────────────────────────
// Small helpers shared by editor panels. Editor-only (depends on ImGui), so it
// lives next to the panels rather than in shared/include/.
//
// (Debug labels used to be drawn here as ImGui text over the view images.
// The renderer draws them inside each view now — IRenderer::DrawDebugText —
// so they are depth-tested and show in nox_game.exe too.)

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

    // ── Asset drag and drop (Phase 18, Step 4) ─────────────────────────────
    // The payload of the asset drag in progress, or nullptr if the mouse
    // isn't carrying one
    inline const AssetDragPayload* PeekAssetDrag() {
        const ImGuiPayload* payload = ImGui::GetDragDropPayload();
        if (!payload || !payload->IsDataType(kAssetPayloadType) ||
            payload->DataSize != static_cast<int>(sizeof(AssetDragPayload)))
            return nullptr;
        return static_cast<const AssetDragPayload*>(payload->Data);
    }

    // Makes the LAST item a drop target for asset drags. acceptable(payload)
    // decides: an acceptable drag gets ImGui's normal highlight and is
    // delivered on release; anything else gets a red outline (status colour,
    // like the error toast) and is never delivered — the refusal is visible
    // before letting go. Returns true on delivery, with the payload COPIED
    // into *out.
    //
    // A copy, not a pointer: on delivery ImGui's EndDragDropTarget() calls
    // ClearDragDrop(), which frees the payload buffer. A pointer into it
    // would dangle the moment this function returns (in a Debug build the
    // freed bytes read as 0xDD — a count of ~3.7 billion).
    template <typename Acceptable>
    bool AssetDropTarget(Acceptable&& acceptable, AssetDragPayload* out) {
        const AssetDragPayload* carried = PeekAssetDrag();
        if (!carried || !ImGui::BeginDragDropTarget()) return false;

        bool delivered = false;
        if (acceptable(*carried)) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetPayloadType);
                payload && payload->DataSize == static_cast<int>(sizeof(AssetDragPayload))) {
                std::memcpy(out, payload->Data, sizeof(AssetDragPayload)); // before EndDragDropTarget frees it
                delivered = true;
            }
        } else {
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                IM_COL32(255, 102, 102, 255), 0.f, 0,
                                                2.f * nox::editor::GetDpiScale());
        }
        ImGui::EndDragDropTarget(); // frees the payload on delivery — *out already holds the copy
        return delivered;
    }

}