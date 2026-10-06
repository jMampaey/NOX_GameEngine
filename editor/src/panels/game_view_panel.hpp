#pragma once

#include <imgui.h>
#include <d3d12.h>

#include "editor_panel.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "play_controller.hpp"
#include "i_debug_draw.hpp"

// ── GameViewPanel ──────────────────────────────────────────────────────────
// Shows the scene through the scene's primary camera entity (IScene::
// GetPrimaryCamera), rendered into its own renderer view. The Scene view is the
// editor's camera; this is what the game sees. No editor overlays: no debug
// draw, labels, gizmos or selection outline.
//
// Per frame, from main.cpp:
//   ResizeView()                         before BeginFrame (resizes + re-copies the SRV)
//   if (WantsRender()) {
//       BeginView(GetView());
//       if (ApplyCamera()) RenderSystem::Draw(...);
//       EndView();
//   }
// Draw() (the ImGui part) then shows the result.
class GameViewPanel : public EditorPanel {
public:
    GameViewPanel() : EditorPanel("Game") {}

    void SetScene(IScene* scene) { m_scene = scene; }
    void SetRenderer(IRenderer* renderer) { m_renderer = renderer; }

    // Optional: coloured border while playing, and the tab comes to the front on Play
    void SetPlayController(PlayController* play) { m_play = play; }

    // Optional: debug rendering in the Game view (the "Debug" toggle in its
    // toolbar). Off by default: the Game view shows what the player sees.
    // What's drawn follows the Debug menu's categories, as in the Scene view.
    void SetDebugDraw(IDebugDraw* debugDraw) { m_debugDraw = debugDraw; }
    [[nodiscard]] bool WantsDebugDraw() const { return showDebugDraw && m_debugDraw; }
    bool showDebugDraw = false;

    // The renderer view this panel shows, and the shader-visible SRV slot
    // (in the ImGui heap) the view's colour target is copied into
    void SetView(const ViewHandle view, const D3D12_CPU_DESCRIPTOR_HANDLE cpu, const D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        m_view   = view;
        m_srvCpu = cpu;
        m_srvGpu = gpu;
    }
    [[nodiscard]] ViewHandle GetView() const { return m_view; }

    // Outside BeginFrame/EndFrame: resize the view to the panel's size from
    // last frame and refresh the SRV slot if the target was recreated
    void ResizeView();

    // True if the view should be rendered this frame: the panel was visible
    // last frame (open, not a hidden tab) and the scene has a primary camera
    [[nodiscard]] bool WantsRender() const;

    // After BeginView(GetView()): sets the primary camera's matrices.
    // False (nothing should be drawn) if there's no primary camera.
    bool ApplyCamera() const;

    // The primary camera's view / projection at this panel's aspect ratio.
    // False if there's no primary camera.
    bool GetCameraMatrices(mat4* outView, mat4* outProj) const;

    void Draw() override;

private:
    IScene*         m_scene    = nullptr;
    IRenderer*      m_renderer = nullptr;
    PlayController* m_play      = nullptr;
    IDebugDraw*     m_debugDraw = nullptr;

    ViewHandle                  m_view   = INVALID_VIEW;
    D3D12_CPU_DESCRIPTOR_HANDLE m_srvCpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE m_srvGpu = {};

    ImVec2 m_lastSize   = {1.f, 1.f};
    bool   m_visible    = false; // drawn (not collapsed / hidden tab) last frame
    bool   m_srvValid   = false; // m_srvCpu holds the current target's SRV
    bool   m_wasEditing = true;  // for bringing the tab to the front on Play
};