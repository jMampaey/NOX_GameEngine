#pragma once

#include "editor_panel.hpp"
#include "i_renderer.hpp"
#include "i_platform.hpp"
#include "editor_camera.hpp"
#include "mouse_capture.hpp"
#include "scene_gizmo.hpp"
#include "i_debug_draw.hpp"
#include "play_controller.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "picking.hpp"
#include "editor_commands.hpp"
#include "view_mode.hpp"
#include "billboard_icons.hpp"
#include "billboards.hpp"
#include "light_gizmos.hpp"
#include "collider_shapes.hpp"
#include "shadow_cascade_gizmo.hpp"
#include <cstdint>
#include <functional>
#include <vector>
#include <imgui.h>
#include <d3d12.h>

#include "user_settings.hpp"

// ── SceneViewPanel ──────────────────────────────────────────────────────────
// Displays the offscreen render target and drives the editor camera.
// Camera flying starts when right-click is pressed over the open viewport and
// lasts until it is released: the cursor is hidden and locked meanwhile
// (MouseCapture), so looking around is unlimited. Losing window focus or
// closing the panel ends it too. While closed, the offscreen target keeps its last size.
//
// A toolbar above the image drives Play mode (PlayController): Play, Pause /
// Resume, Step, Stop. While playing or paused the image gets a coloured border
// and the toolbar says so, so edits made during Play — which Stop throws away —
// are never mistaken for real ones. On its right: the view mode dropdown and
// the gizmo controls, with the Show dropdown (icons, light ranges, shadow
// cascades) between them.

class SceneViewPanel : public EditorPanel {
public:
    // The Scene view: the scene through the editor camera, with editor
    // overlays (debug draw, gizmos, the selection outline, billboards).
    // Renders into the renderer's DEFAULT_VIEW. The Game view is GameViewPanel.
    SceneViewPanel() : EditorPanel("Scene") {}

    void SetOffscreenHandles(const D3D12_CPU_DESCRIPTOR_HANDLE cpu, const D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        m_offscreenCpu = cpu;
        m_offscreenSrv = gpu;
    }

    void SetRenderer(IRenderer* renderer) { m_renderer = renderer; }
    void SetPlatform(IPlatform* platform) { m_platform = platform; }

    // Optional. The debug shapes and labels themselves are drawn by the
    // renderer inside the view (IDebugDraw::Draw in main.cpp)
    void SetDebugDraw(IDebugDraw* debugDraw) { m_debugDraw = debugDraw; }

    // Optional: without it the Play toolbar isn't shown
    void SetPlayController(PlayController* play) { m_play = play; }

    // Picking: a left click on the image selects the entity under the mouse:
    // a billboard icon if one is there (that entity itself), else the
    // closest mesh bounding box. In a hierarchy the first click selects the
    // root, each further click one level deeper towards the mesh that was
    // hit, and Alt+click the hit mesh itself (Picking::SelectInHierarchy).
    // With Ctrl or Shift held (Multi-select) there is no drilling down: the
    // click adds or toggles the root (Alt: the hit itself).
    // Needs the scene and the mesh registry; onEntityPicked receives the
    // entity, or INVALID_ENTITY for a click on empty space.
    void SetScene(IScene* scene) { m_scene = scene; }
    void SetMeshRegistry(MeshRegistry* meshes) { m_meshes = meshes; }
    void SetMaterialRegistry(MaterialRegistry* materials) { m_materials = materials; } // a dropped material is requested
    // The selection outline resolves materials with it, so a Mask material's
    // cut-out pixels aren't outlined (PBR step 6). Without it (or without
    // the material registry) everything is outlined as opaque.
    void SetTextureRegistry(const TextureRegistry* textures) { m_textures = textures; }
    std::function<void(EntityID)> onEntityPicked;

    // Drag and drop (Phase 18, Step 4): meshes dropped from the Content
    // Browser become new entities — named after the file, nox.Mesh set, no
    // material — where the cursor ray hits the scene, else on the ground
    // plane y = 0, else 10 m in front of the camera; several meshes side by
    // side. Refused while playing and for anything that isn't only meshes.
    // onEntitiesCreated receives them (EditorUI selects them and marks the
    // scene dirty).
    std::function<void(const std::vector<EntityID>&)> onEntitiesCreated;

    // A material dropped from the Content Browser onto the entity under the
    // cursor (Phase 19, Step 6): assigned to it, its tint override kept. A
    // material over empty space is refused like any wrong drop — the red
    // outline shows before letting go. onMaterialAssigned receives the entity
    // (EditorUI selects it and marks the scene dirty). Not while playing.
    std::function<void(EntityID)> onMaterialAssigned;

    // Gizmo: translate / rotate / scale the selection's primary in the Scene
    // view. getSelected returns the primary; onTransformEdited is called
    // after every gizmo change (mark the scene dirty, move the physics body
    // while playing) — the same contract as the Inspector's transform fields.
    std::function<EntityID()>     getSelected;
    std::function<void(EntityID)> onTransformEdited;

    // Every selected entity (Multi-select, step 3): the outline, the
    // billboard tint and the light / camera shapes cover all of them.
    // Without it, only getSelected's entity counts.
    std::function<const std::vector<EntityID>&()> getSelection;

    // Gizmo drags, material drops and mesh drops go on the undo stack through
    // these (Phase 20): one step per drag or drop. Without them the view still
    // edits, but not undoably.
    void SetCommands(EditorCommands* commands) { m_commands = commands; }

    // The gizmo's settings (operation, space, snap steps) — public so a menu
    // or saved editor settings can change them
    SceneGizmo gizmo;

    // What this view shows (Lighting step 7): the toolbar's dropdown sets it,
    // ApplyCamera hands it to the renderer. Kept in the editor state
    // (EditorSessionState::sceneViewMode) by EditorUI.
    ViewMode viewMode = ViewMode::Lit;

    // Shadows step 5: the Game camera's shadow cascades as boxes (Show >
    // Shadows), in the Shadow Cascades view mode's colours. A debugging aid,
    // so not saved: off at every start.
    bool showShadowCascades = false;

    // Billboards and gizmos (roadmap: Editor billboards, step 6): icon size,
    // hidden alpha, the categories shown and "always show light ranges" live in
    // the user settings (EditorBillboardSettings). The view reads them through
    // this pointer every frame and its Show menu writes them, so a change is
    // saved with the other preferences. Without it, the defaults apply.
    void SetBillboardSettings(EditorBillboardSettings* settings) { m_billboardSettings = settings; }
    [[nodiscard]] const EditorBillboardSettings& BillboardSettings() const {
        return m_billboardSettings ? *m_billboardSettings : m_defaultBillboards;
    }

    // The Game view's aspect ratio (GameViewPanel::AspectRatio), so a
    // camera's frustum gizmo (and the shadow cascades) show what the game
    // sees. 0: not known, 16:9.
    void SetGameViewAspect(const float aspect) { m_gameViewAspect = aspect; }

    // Returns the content region size measured last frame.
    [[nodiscard]] ImVec2 GetSize() const { return m_lastSize; }

    // Public camera so editor_ui can expose it if needed
    EditorCamera camera;

    void Draw() override;

    // Moves the editor camera (fly mode, mouse lock). Before BeginFrame.
    // Also keeps the renderer's debug text at the editor's DPI scale
    // (IRenderer::SetDebugTextScale, which must be called outside a frame)
    // and the billboard icon atlas in step with the DPI scale and the
    // registered components (rebuilt only when either changes).
    void Update(float deltaTime);

    // After BeginView(DEFAULT_VIEW): sets the editor camera's matrices and
    // this view's view mode
    void ApplyCamera() const;

    // Editor-only rendering into the Scene view: the selection outline (every
    // selected entity and its children), the light and camera gizmos (and
    // the shadow cascades, when shown), the colliders, then the billboards. Call between
    // BeginView(DEFAULT_VIEW) and EndView, after the scene and before debug lines.
    void DrawSceneOverlays() const;

    // Look of the selection outline. widthPixels is at 100% scaling and is
    // multiplied by the editor's DPI scale when drawn. Defaults: theme accent, 2 px.
    OutlineStyle outlineStyle = {{86.f / 255.f, 156.f / 255.f, 1.f, 1.f}, 2.f, 0.35f};

    // Drawn (open, not collapsed or a hidden tab) last frame
    [[nodiscard]] bool IsVisible() const { return IsOpen() && m_visible; }

private:
    // Left click (press and release on the image without dragging): ray from
    // the editor camera through the mouse, then Picking::PickEntity.
    // imageHovered: the image itself was hovered (sampled right after it)
    void HandlePicking(const ImVec2& imageMin, const ImVec2& imageSize, bool imageHovered);

    // Mesh and material drops onto the image (see onEntitiesCreated, onMaterialAssigned)
    void HandleAssetDrop(const ImVec2& imageMin, const ImVec2& imageSize);

    // The (loaded) mesh entity under the mouse, or INVALID_ENTITY; *outDistance
    // receives the ray distance of the hit
    [[nodiscard]] EntityID PickUnderCursor(const ImVec2& imageMin, const ImVec2& imageSize, float* outDistance) const;

    // World-space ray from the editor camera through the mouse, for the image
    // at imageMin / imageSize (the matrices the view was rendered with)
    [[nodiscard]] Ray MouseRay(const ImVec2& imageMin, const ImVec2& imageSize) const;

    // The selected entity's gizmo, its toolbar and W / E / R; with several
    // top-most entities selected, the group's (DrawGroupGizmo)
    void DrawGizmo(const ImVec2& imageMin, const ImVec2& imageSize);

    // One gizmo for several entities at their average position (Multi-select,
    // step 5). A whole drag is one undo step (RecordComponentEdits on release).
    void DrawGroupGizmo(const std::vector<EntityID>& group, const ImVec2& imageMin, const ImVec2& imageSize);

    // The toolbar's Show dropdown: icon categories, light ranges, shadow cascades
    void DrawShowMenu();
    [[nodiscard]] static float ShowMenuWidth();

    // Rebuilds the billboard icon atlas when the icon size (DPI) or the set
    // of component icons changed. Outside the renderer's frame (Update)
    void UpdateBillboardAtlas();

    // The billboards, after the gizmo shapes (DrawSceneOverlays)
    void DrawBillboards() const;

    // Light ranges, light directions and camera frustums (DrawSceneOverlays)
    void DrawGizmoShapes() const;

    // The Game camera's shadow cascades, when showShadowCascades (DrawGizmoShapes)
    void DrawShadowCascades() const;

    // Colliders from the components (Demo scene, step 0): every selected
    // entity's always; every other one's while debug drawing shows the
    // physics overlay. While playing with the overlay on, the overlay already
    // draws the real bodies, so nothing is added. Needs the debug draw module
    void DrawColliders() const;

    // Every selected entity: getSelection's, else getSelected's one
    [[nodiscard]] const std::vector<EntityID>& SelectedEntities() const;

    // The entity whose billboard is under the mouse (nearest to the camera
    // if several overlap), or INVALID_ENTITY. HandlePicking tries this before
    // the mesh bounds
    [[nodiscard]] EntityID PickBillboard(const ImVec2& imageMin, const ImVec2& imageSize) const;

    EditorCommands* m_commands     = nullptr;
    bool            m_gizmoMerging = false; // a gizmo drag's undo merge is open

    // Group gizmo: a drag is under way, and every entity's transform from
    // before it (recorded as one step when it ends)
    bool                                         m_groupDragging = false;
    std::vector<EditorCommands::ComponentBefore> m_groupBefore;

    D3D12_CPU_DESCRIPTOR_HANDLE m_offscreenCpu = {};
    D3D12_GPU_DESCRIPTOR_HANDLE m_offscreenSrv = {};
    ImVec2 m_lastSize = {1.f, 1.f};
    IRenderer* m_renderer = nullptr;
    IPlatform* m_platform = nullptr;
    IDebugDraw* m_debugDraw = nullptr;
    PlayController* m_play = nullptr;
    IScene*       m_scene   = nullptr;
    MeshRegistry* m_meshes  = nullptr;
    MaterialRegistry* m_materials = nullptr;
    const TextureRegistry* m_textures = nullptr; // selection outline: alpha-masked materials
    float         m_debugTextScale = 0.f; // last scale given to the renderer; 0 = not yet
    bool          m_pickArmed = false; // left button went down on the image
    bool         m_hovered = false;
    bool         m_visible = true;
    MouseCapture m_mouseCapture; // active while flying; hides + locks the cursor

    // Billboards. The atlas texture is freed with the renderer's other
    // textures at its Shutdown. m_atlasCell / m_atlasCodepoints are what the
    // last build attempt used, successful or not, so a missing font is
    // reported once and not retried every frame.
    EditorBillboardSettings*        m_billboardSettings = nullptr; // EditorUI's; see SetBillboardSettings
    EditorBillboardSettings         m_defaultBillboards;           // used without them (tests, tools)
    float                           m_gameViewAspect = 0.f;        // camera gizmos; see SetGameViewAspect
    nox::editor::BillboardIconAtlas m_iconAtlas;
    float                           m_atlasCell = 0.f;
    std::vector<uint32_t>           m_atlasCodepoints;
    mutable std::vector<nox::editor::EntityBillboard> m_billboards; // reused between frames
    mutable std::vector<Billboard>                    m_billboardItems;

    // Gizmo shapes, reused between frames: one entity's shapes, and the line
    // points for the selection and for the other lights
    mutable std::vector<nox::editor::GizmoShape> m_gizmoShapes;
    mutable std::vector<vec3>                    m_gizmoSelectedLines;
    mutable std::vector<vec3>                    m_gizmoOtherLines;
    mutable std::vector<EntityID>                m_gizmoEntities;

    // Colliders (DrawColliders), reused between frames
    mutable std::vector<DebugBodyInfo> m_colliderBodies;
    mutable std::vector<EntityID>      m_colliderEntities;

    // Shadow cascade boxes, one line list per cascade, reused between frames
    mutable std::vector<vec3> m_cascadeLines[ShadowCascadeBounds::kMaxCascades];

    mutable std::vector<EntityID> m_singleSelection; // SelectedEntities without getSelection
};