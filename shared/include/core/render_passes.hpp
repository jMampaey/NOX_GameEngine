#pragma once

#include <cstdint>

/// @file
/// The renderer's passes, and their measured GPU times (IRenderer::GetPassTimings).

/// The parts of a view the renderer times on the GPU (Lighting step 7).
///
/// Times are per frame, summed over every view drawn in it (Scene view plus
/// Game view in the editor), and over every submitted list for EditorUI. Overlays are timed by kind, however often a view
/// switches between them. The numbers are stored and never change; new passes go at the end.
enum class RenderPass : uint32_t {
    /// After BeginView's clears, up to the tonemap: the meshes' shading (the
    /// light loop). Without the depth prepass, the whole scene pass.
    Shading    = 0,
    Scene      = 0, ///< The old name of Shading, kept so existing code compiles.
    Tonemap    = 1, ///< HDR to display colour (exposure, ACES, sRGB).
    Outline    = 2, ///< DrawOutline: the selection outline's mask and edge passes.
    DebugLines = 3, ///< DrawDebugLines.
    DebugText  = 4, ///< DrawDebugText.
    Billboards = 5, ///< DrawBillboards: the editor's icons in the Scene view; 0 in nox_game.exe.
    EditorUI   = 6, ///< Command lists handed to SubmitCommandList (the editor's ImGui); 0 in nox_game.exe.
    /// The depth-only pass before Shading (IRenderer::SetDepthPrepass); 0 with the prepass off.
    DepthPrepass = 7,
    /// The directional light's shadow maps, every cascade (IRenderer::SetShadowSettings);
    /// 0 with shadows off or no directional light casting them.
    Shadows = 8,
};

/// The number of RenderPass values.
inline constexpr uint32_t kRenderPassCount = 9;

/// The passes in the order a frame runs them, for display (the Performance panel).
inline constexpr RenderPass kRenderPassFrameOrder[kRenderPassCount] = {
    RenderPass::Shadows,    RenderPass::DepthPrepass, RenderPass::Shading,    RenderPass::Tonemap,
    RenderPass::Outline,    RenderPass::DebugLines,   RenderPass::DebugText,  RenderPass::Billboards,
    RenderPass::EditorUI,
};

/// The name shown in the Performance panel.
/// @param pass The pass.
/// @return Its label, or "Unknown" for a value out of range.
constexpr const char* RenderPassLabel(const RenderPass pass) {
    switch (pass) {
        case RenderPass::Shading:      return "Shading";
        case RenderPass::Tonemap:      return "Tonemap";
        case RenderPass::Outline:      return "Outline";
        case RenderPass::DebugLines:   return "Debug lines";
        case RenderPass::DebugText:    return "Debug text";
        case RenderPass::Billboards:   return "Billboards";
        case RenderPass::EditorUI:     return "Editor UI";
        case RenderPass::DepthPrepass: return "Depth prepass";
        case RenderPass::Shadows:      return "Shadows";
    }
    return "Unknown";
}

/// GPU time per pass in milliseconds, averaged over the last frames
/// (IRenderer::GetPassTimings).
struct PassTimings {
    float ms[kRenderPassCount] = {}; ///< Indexed by RenderPass.
    float frameMs              = 0.f; ///< The whole frame (as GetLastGPUFrameTimeMs), averaged the same way.
    uint32_t frames            = 0;   ///< How many frames the average covers (0: nothing measured yet).

    /// The time of one pass.
    /// @param pass The pass.
    /// @return Its average time in milliseconds.
    [[nodiscard]] float Of(const RenderPass pass) const { return ms[static_cast<uint32_t>(pass)]; }
};