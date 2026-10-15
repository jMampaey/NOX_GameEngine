#pragma once

#include <imgui.h>
#include <d3d12.h>

#include "editor_panel.hpp"
#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "mouse_capture.hpp"
#include "play_controller.hpp"
#include "i_debug_draw.hpp"
#include "view_mode.hpp"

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
//
// ── Game input focus (Phase 28, Step 5) ────────────────────────────────────
// While playing, the game gets keyboard, mouse and gamepad input only while
// the Game view has input focus — like Unreal's Play In Editor:
//   - Play gives the Game view focus (when it is visible)
//   - clicking the Game view while playing gives it focus again (the click
//     itself doesn't reach the game: engine.input ignores keys held when
//     input is enabled)
//   - Shift+F1 releases it, as does Stop, hiding the Game view, or another
//     window becoming active (Alt+Tab)
// With focus, the cursor is hidden and locked (MouseCapture) and ImGui gets no
// mouse or keyboard at all, so the editor's shortcuts, gizmos and camera
// never see game input; without it, the game sees nothing.
//
// ── Escape stops playing (Phase 29) ────────────────────────────────────────
// Escape while playing (or paused) stops Play mode, like Unreal: always while
// the game has input focus, and otherwise as long as the editor isn't using
// Escape itself — no popup or modal open, no text field being edited, no
// press-to-bind listening (those cancel with Escape instead).
//
// UpdateInputFocus() runs once per frame in main.cpp, before input is enabled
// or disabled for the frame.
class GameViewPanel : public EditorPanel {
public:
    GameViewPanel() : EditorPanel("Game") {}
    ~GameViewPanel() { ReleaseInputFocus(); }

    void SetScene(IScene* scene) { m_scene = scene; }
    void SetRenderer(IRenderer* renderer) { m_renderer = renderer; }

    // Optional: coloured border while playing, and the tab comes to the front on Play
    void SetPlayController(PlayController* play) { m_play = play; }

    // Input focus needs both: Shift+F1 and Escape are read from the platform
    // (ImGui gets no keyboard while the game has focus), the cursor is locked
    // to the window
    void SetPlatform(IPlatform* platform) { m_platform = platform; }
    void SetWindow(void* hwnd) { m_hwnd = hwnd; }

    // Optional: debug rendering in the Game view (the "Debug" toggle in its
    // toolbar). Off by default: the Game view shows what the player sees.
    // What's drawn follows the Debug menu's categories, as in the Scene view.
    void SetDebugDraw(IDebugDraw* debugDraw) { m_debugDraw = debugDraw; }
    [[nodiscard]] bool WantsDebugDraw() const { return showDebugDraw && m_debugDraw; }
    bool showDebugDraw = false;

    // What this view shows (Lighting step 7), independent of the Scene view's:
    // the toolbar's dropdown sets it, ApplyCamera hands it to the renderer.
    // Kept in the editor state (EditorSessionState::gameViewMode) by EditorUI.
    ViewMode viewMode = ViewMode::Lit;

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

    // After BeginView(GetView()): sets the primary camera's matrices and this
    // view's view mode. False (nothing should be drawn) if there's no primary camera.
    bool ApplyCamera() const;

    // Width / height of the panel's image as last drawn, which the game
    // camera renders at. 0 before the panel was ever drawn. Kept while the
    // panel is closed: the last size it had.
    [[nodiscard]] float AspectRatio() const {
        return m_lastSize.x > 1.f && m_lastSize.y > 1.f ? m_lastSize.x / m_lastSize.y : 0.f;
    }

    // The primary camera's view / projection at this panel's aspect ratio.
    // False if there's no primary camera.
    bool GetCameraMatrices(mat4* outView, mat4* outProj) const;

    // ── Game input focus ───────────────────────────────────────────────────
    // Once per frame, before the frame's input is enabled / disabled:
    // stops Play on Escape, applies a requested focus, releases it when it
    // must go, keeps the locked cursor in place
    void UpdateInputFocus();
    [[nodiscard]] bool HasInputFocus() const { return m_focused; }
    void ReleaseInputFocus(); // safe when not focused; main.cpp calls it before ImGui shuts down

    void Draw() override;

private:
    void TakeInputFocus();
    [[nodiscard]] bool IsPlaying() const { return m_play && !m_play->IsEditing(); }

    // Without game focus: is the editor using Escape (popup, text field,
    // press-to-bind)? Then Escape is the editor's, not a Stop.
    [[nodiscard]] static bool EditorWantsEscape();

    IScene*         m_scene    = nullptr;
    IRenderer*      m_renderer = nullptr;
    PlayController* m_play      = nullptr;
    IDebugDraw*     m_debugDraw = nullptr;
    IPlatform*      m_platform  = nullptr;
    void*           m_hwnd      = nullptr;

    ViewHandle                  m_view   = INVALID_VIEW;
    D3D12_CPU_DESCRIPTOR_HANDLE m_srvCpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE m_srvGpu = {};

    ImVec2 m_lastSize   = {1.f, 1.f};
    bool   m_visible    = false; // drawn (not collapsed / hidden tab) last frame
    bool   m_srvValid   = false; // m_srvCpu holds the current target's SRV
    bool   m_wasEditing = true;  // for bringing the tab to the front on Play

    // Input focus
    MouseCapture m_capture;
    bool         m_focused        = false;
    bool         m_focusRequested = false; // Play started or the image was clicked: take focus next update
    bool         m_releaseHeld    = false; // Shift+F1 was down last frame (edge detection)
    bool         m_escapeHeld     = false; // Escape was down last frame (edge detection)
    bool         m_setImGuiFlags  = false; // we set NoMouse / NoKeyboard, so we clear them again
};