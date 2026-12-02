#include "scene_view_panel.hpp"
#include "panel_utils.hpp"
#include "play_toolbar.hpp"
#include "view_mode_combo.hpp"
#include "math.hpp"
#include "picking.hpp"
#include "scene_edit.hpp"
#include "asset_drag_drop.hpp"
#include "log.hpp"
#include "selection_outline.hpp"
#include "editor_theme.hpp"
#include "component_registry.hpp"

#include <algorithm>
#include <cmath>
#include <string>

void SceneViewPanel::Draw() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool visible = ImGui::Begin(GetName(), OpenFlag());
    ImGui::PopStyleVar(); // only the window itself needs zero padding

    m_visible = visible;
    if (!visible) {
        // Collapsed or a hidden tab — can't be hovered
        m_hovered = false;
        ImGui::End();
        return;
    }

    // Same toolbar as the Game view, plus the view mode, the Show dropdown and
    // the gizmo controls on the right
    const float spacing       = ImGui::GetStyle().ItemSpacing.x;
    const float trailingWidth = ViewModeCombo::Width() + spacing + ShowMenuWidth() + spacing +
                                SceneGizmo::ControlsWidth();
    PlayToolbar::Draw(
        m_play,
        [this] {
            ViewModeCombo::Draw("##SceneViewMode", &viewMode);
            ImGui::SameLine();
            DrawShowMenu();
            ImGui::SameLine();
            gizmo.DrawControls();
        },
        trailingWidth);

    // Fixed aspect ratio: black bars fill the rest; the render target (and the
    // camera's aspect) use only the image's size
    const PanelUtils::ViewRect rect = PanelUtils::BeginLetterbox();
    const ImVec2               size = rect.size;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) {
        // Debug shapes and labels are already in the image (drawn by the renderer)
        ImGui::Image(m_offscreenSrv.ptr, size);
        const ImVec2 imageMin     = ImGui::GetItemRectMin();
        const ImVec2 imageMax     = ImGui::GetItemRectMax();
        const bool   imageHovered = ImGui::IsItemHovered();

        DrawGizmo(imageMin, size);          // before picking: a click on a handle isn't a pick
        HandlePicking(imageMin, size, imageHovered);
        HandleAssetDrop(imageMin, size);    // right after the image: the drop target is the image item

        // While playing or paused: a border that can't be missed
        if (m_play && !m_play->IsEditing()) {
            const bool  paused = m_play->Current() == PlayController::Mode::Paused;
            const ImU32 color  = paused ? IM_COL32(90, 160, 255, 255) : IM_COL32(255, 150, 40, 255);
            ImGui::GetWindowDrawList()->AddRect(imageMin, imageMax, color, 0.f, 0, 3.f);
        }
    }

    // Track hover state for camera activation
    m_hovered = ImGui::IsWindowHovered();

    ImGui::End();

    // Closed with the window's X this frame: the mouse was over the window,
    // so don't leave a stale hover behind for when it is reopened
    if (!IsOpen()) m_hovered = false;
}

float SceneViewPanel::ShowMenuWidth() {
    return ImGui::CalcTextSize("Show").x + ImGui::GetStyle().FramePadding.x * 2.f;
}

void SceneViewPanel::DrawShowMenu() {
    // Writes the user settings directly (they autosave), so the choice
    // survives a restart. Checkboxes, not menu items: the popup stays open
    // while several are toggled
    EditorBillboardSettings& s = m_billboardSettings ? *m_billboardSettings : m_defaultBillboards;

    if (ImGui::Button("Show###SceneShow")) ImGui::OpenPopup("##SceneShowMenu");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Editor icons and gizmos in the Scene view");

    if (ImGui::BeginPopup("##SceneShowMenu")) {
        ImGui::SeparatorText("Icons");
        ImGui::Checkbox("Lights", &s.showLights);
        ImGui::Checkbox("Cameras", &s.showCameras);
        ImGui::Checkbox("Other", &s.showOther);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Other entities without a mesh, e.g. game components");

        ImGui::SeparatorText("Gizmos");
        ImGui::Checkbox("Always Show Light Ranges", &s.alwaysShowLightRanges);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Every light's range and direction, not only the selected one's");

        // Shadows step 5: not a user setting, a debugging aid (off at every start)
        ImGui::SeparatorText("Shadows");
        ImGui::Checkbox("Cascades (Game Camera)", &showShadowCascades);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The boxes the Game camera's shadow cascades cover: red, green, blue, yellow,\n"
                              "as in the Shadow Cascades view mode. Needs a primary camera and a\n"
                              "directional light with Cast Shadows. Not saved.");

        ImGui::Separator();
        ImGui::TextDisabled("Icon size and opacity: Edit > Preferences > Editor > Billboards");
        ImGui::EndPopup();
    }
}

void SceneViewPanel::Update(const float deltaTime) {
    // Debug text at the editor's DPI scale, like the rest of the UI. Here
    // because this runs outside the renderer's frame, where a new scale (a
    // rebaked font atlas) is allowed; only when it changes
    if (m_renderer) {
        const float dpi = nox::editor::GetDpiScale();
        if (dpi != m_debugTextScale) {
            m_renderer->SetDebugTextScale(dpi);
            m_debugTextScale = dpi;
        }
    }

    // Outside the frame as well: a rebuild uploads a texture and may destroy the old one
    UpdateBillboardAtlas();

    if (!m_platform || !m_renderer) return;

    void* const hwnd    = m_platform->GetWindowHandle();
    const bool  rmbDown = m_platform->IsMouseButtonDown(MouseButton::Right);

    // ── Fly mode ───────────────────────────────────────────────────────────
    // Starts on RMB over the viewport; once started, hover no longer matters
    // (the cursor is hidden and locked), only the button. Ends on release,
    // on focus loss (Alt+Tab, another window) or when the panel closes, so the
    // cursor can never get stuck hidden.
    const bool wasFlying = m_mouseCapture.IsActive();
    const bool flying    = rmbDown && IsOpen() && MouseCapture::HasFocus(hwnd) && (wasFlying || m_hovered);

    if (flying && !wasFlying) m_mouseCapture.Begin(hwnd);
    if (!flying && wasFlying) m_mouseCapture.End();

    // ── Mouse delta for camera look ────────────────────────────────────────
    // Measured from the lock point and warped back each frame, so there is no
    // screen edge. Zero on the first frame (RMB just pressed), so the camera
    // never jumps.
    float dx = 0.f, dy = 0.f;
    if (flying && wasFlying) m_mouseCapture.ConsumeDelta(dx, dy);

    camera.Update(m_platform, deltaTime, flying, dx, dy);
}

void SceneViewPanel::UpdateBillboardAtlas() {
    if (!m_renderer || !m_scene) return;
    const ComponentRegistry* registry = m_scene->GetComponentRegistry();
    if (!registry) return;

    // Baked at the size it is drawn at: sharp at 100% and at any DPI scale
    const float cell = nox::editor::ClampIconCellPixels(BillboardSettings().size * nox::editor::GetDpiScale());

    // A game.dll reload can bring components with new icons. Cheap enough per
    // frame: the registry holds at most a few hundred types
    std::vector<uint32_t> codepoints = nox::editor::BillboardCodepoints(*registry);
    if (cell == m_atlasCell && codepoints == m_atlasCodepoints) return;

    m_atlasCell       = cell;
    m_atlasCodepoints = std::move(codepoints);
    if (m_iconAtlas.BuildFromFile(m_renderer, nox::editor::EditorIconFontPath(), m_atlasCodepoints, cell))
        Log::Info("Billboards: icon atlas baked, {} icons at {:.0f} px", m_iconAtlas.Cells().size(), cell);
    // On failure BuildFromFile logged why; the view simply shows no icons
}

void SceneViewPanel::HandlePicking(const ImVec2& imageMin, const ImVec2& imageSize, const bool imageHovered) {
    // Arm on a left press over the image itself — not the toolbars, the black
    // bars or a gizmo handle — and not while flying the camera
    const bool overSomethingElse = ImGui::IsAnyItemHovered() || gizmo.IsCapturingMouse();
    if (imageHovered && !overSomethingElse && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !m_mouseCapture.IsActive())
        m_pickArmed = true;

    if (!m_pickArmed || !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return;
    m_pickArmed = false;

    // A drag (later: a gizmo drag or a box select) is not a click
    const float threshold = ImGui::GetIO().MouseDragThreshold;
    if (ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] > threshold * threshold) return;
    if (!imageHovered || !m_scene || !m_meshes || !m_renderer || !onEntityPicked) return;

    // Billboards first (step 4): an icon is drawn over whatever is behind it,
    // so a click on it means its entity. That entity itself, not its root: a
    // lamp under a "Room" parent is what you clicked, not the room
    if (const EntityID icon = PickBillboard(imageMin, imageSize); icon != INVALID_ENTITY) {
        onEntityPicked(icon);
        return;
    }

    const Ray ray = MouseRay(imageMin, imageSize);

    const auto bounds = [this](const AssetID& mesh, vec3* outMin, vec3* outMax) {
        const MeshHandle handle = m_meshes->Get(mesh);
        return handle != INVALID_MESH && m_renderer->GetMeshBounds(handle, outMin, outMax);
    };

    // Root first, each further click one level deeper; Alt+click picks the
    // hit itself (Picking::SelectInHierarchy). With Ctrl or Shift held
    // (Multi-select) there is no drilling down from the primary: the click
    // adds or toggles the root, so Ctrl+clicking a second object under the
    // primary's parent toggles that object's root rather than a child
    const ImGuiIO& io       = ImGui::GetIO();
    const bool     building = io.KeyCtrl || io.KeyShift;
    const EntityID hit      = Picking::PickEntity(m_scene, ray, bounds);
    const EntityID selected = building ? INVALID_ENTITY : (getSelected ? getSelected() : INVALID_ENTITY);
    onEntityPicked(Picking::SelectInHierarchy(m_scene, hit, selected, io.KeyAlt));
}

EntityID SceneViewPanel::PickBillboard(const ImVec2& imageMin, const ImVec2& imageSize) const {
    // Only icons that are drawn can be clicked: no atlas, no icons. Hidden
    // categories are left out by Collect, so they can't be picked either
    if (!m_scene || !m_iconAtlas.IsReady()) return INVALID_ENTITY;

    nox::editor::Billboards::Collect(m_scene, UserSettings::BillboardFilterFrom(BillboardSettings()), m_billboards);
    if (m_billboards.empty()) return INVALID_ENTITY;

    // The view's render target is the image's size in whole pixels (main.cpp
    // resizes it to it), and the shader works in those pixels
    const float  width  = std::floor(imageSize.x);
    const float  height = std::floor(imageSize.y);
    const ImVec2 mouse  = ImGui::GetMousePos();
    const float  aspect = height > 0.f ? width / height : 1.f;
    return nox::editor::Billboards::PickAt(m_billboards, mouse.x - imageMin.x, mouse.y - imageMin.y,
                                           camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect), width,
                                           height, m_iconAtlas.CellPixels());
}

Ray SceneViewPanel::MouseRay(const ImVec2& imageMin, const ImVec2& imageSize) const {
    // Mouse → NDC of the image (-1..1, y up)
    const ImVec2 mouse = ImGui::GetMousePos();
    const float  ndcX  = (mouse.x - imageMin.x) / imageSize.x * 2.f - 1.f;
    const float  ndcY  = 1.f - (mouse.y - imageMin.y) / imageSize.y * 2.f;

    // The same matrices the Scene view was rendered with
    const float aspect = imageSize.y > 0.f ? imageSize.x / imageSize.y : 1.f;
    return Picking::RayFromViewport(ndcX, ndcY, camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect));
}

EntityID SceneViewPanel::PickUnderCursor(const ImVec2& imageMin, const ImVec2& imageSize, float* outDistance) const {
    if (!m_scene || !m_meshes || !m_renderer) return INVALID_ENTITY;

    // Whatever the cursor points at, if it is a (loaded) mesh entity
    const auto bounds = [this](const AssetID& mesh, vec3* outMin, vec3* outMax) {
        const MeshHandle handle = m_meshes->Get(mesh);
        return handle != INVALID_MESH && m_renderer->GetMeshBounds(handle, outMin, outMax);
    };
    float          distance = 0.f;
    const EntityID hit      = Picking::PickEntity(m_scene, MouseRay(imageMin, imageSize), bounds, &distance);
    if (hit != INVALID_ENTITY && outDistance) *outDistance = distance;
    return hit;
}

void SceneViewPanel::HandleAssetDrop(const ImVec2& imageMin, const ImVec2& imageSize) {
    // Edits made while playing would be thrown away by Stop
    const bool canEdit = m_scene && (!m_play || m_play->IsEditing());

    // A material is dropped ONTO an entity, so what is under the cursor decides
    // whether the drop is accepted — found every frame of the drag, so a drop
    // on empty space shows the red "refused" outline before the button is released
    EntityID materialTarget = INVALID_ENTITY;
    if (canEdit && ImGui::IsMouseHoveringRect(imageMin, {imageMin.x + imageSize.x, imageMin.y + imageSize.y}))
        if (const AssetDragPayload* carried = PanelUtils::PeekAssetDrag();
            carried && AssetDragDrop::AcceptsEntityMaterial(*carried, nullptr))
            materialTarget = PickUnderCursor(imageMin, imageSize, nullptr);

    AssetDragPayload drop;
    if (!PanelUtils::AssetDropTarget(
            [&](const AssetDragPayload& p) {
                if (!canEdit) return false;
                if (AssetDragDrop::AcceptsSceneView(p)) return true; // meshes: new entities
                return AssetDragDrop::AcceptsEntityMaterial(p, nullptr) && materialTarget != INVALID_ENTITY;
            },
            &drop))
        return;

    // ── A material onto the entity under the cursor ────────────────────────
    if (AssetID material; AssetDragDrop::AcceptsEntityMaterial(drop, &material)) {
        if (materialTarget == INVALID_ENTITY) return;
        const bool assigned = m_commands ? m_commands->AssignMaterial(materialTarget, material) // one undo step
                                         : SceneEdit::AssignMaterial(m_scene, materialTarget, material);
        if (!assigned) return;
        if (m_materials) m_materials->Request(material); // loaded at the next FlushPending
        char name[128] = {};
        m_scene->GetEntityName(materialTarget, name, sizeof(name));
        Log::Info("Scene: assigned a dropped material to '{}'", name);
        if (onMaterialAssigned) onMaterialAssigned(materialTarget);
        return;
    }

    // ── Meshes: new entities ───────────────────────────────────────────────
    if (!AssetDragDrop::AcceptsSceneView(drop)) return; // the delivered copy, checked again (count is bounded)

    const Ray ray = MouseRay(imageMin, imageSize);

    // On whatever the cursor points at, if it is a (loaded) mesh entity
    float hitDistance = -1.f;
    float distance    = 0.f;
    if (PickUnderCursor(imageMin, imageSize, &distance) != INVALID_ENTITY) hitDistance = distance;

    constexpr float kSpacing = 2.f; // metres between meshes dropped together
    const vec3              center    = AssetDragDrop::DropPoint(ray, hitDistance);
    const std::vector<vec3> positions = AssetDragDrop::SpreadPositions(center, AssetDragDrop::GroundRight(ray),
                                                                   AssetDragDrop::TopLevelCount(drop), kSpacing);

    // Meshes become entities; a model becomes a parent with a child per mesh (E2)
    std::vector<AssetID>        meshes;
    const std::vector<EntityID> created = AssetDragDrop::CreateDropped(m_scene, drop, positions, &meshes);
    if (m_meshes)
        for (const AssetID& mesh : meshes) m_meshes->Request(mesh); // loaded at the next FlushPending

    // All of them are one undo step
    if (m_commands && !created.empty()) {
        char name[64] = {};
        m_scene->GetEntityName(created.front(), name, sizeof(name));
        m_commands->RecordCreated(created, created.size() == 1
                                               ? "Drop \"" + std::string(name) + "\""
                                               : "Drop " + std::to_string(created.size()) + " items");
    }
    Log::Info("Scene: created {} entit{} from dropped meshes", created.size(), created.size() == 1 ? "y" : "ies");
    if (!created.empty() && onEntitiesCreated) onEntitiesCreated(created);
}

void SceneViewPanel::DrawGizmo(const ImVec2& imageMin, const ImVec2& imageSize) {
    const bool flying = m_mouseCapture.IsActive();

    // Several top-most entities selected: one gizmo for the whole group, at
    // their average position (Multi-select, step 5)
    if (const std::vector<EntityID> group = GroupTransform::TopMost(m_scene, SelectedEntities()); group.size() > 1) {
        DrawGroupGizmo(group, imageMin, imageSize);
        if (m_hovered && !flying) gizmo.HandleShortcuts();
        return;
    }
    // A group drag can't outlive its group (the selection changed under it)
    m_groupDragging = false;

    // Handles for the selected entity, with the matrices the view was rendered with
    if (const EntityID selected = getSelected ? getSelected() : INVALID_ENTITY; selected != INVALID_ENTITY) {
        const float aspect = imageSize.y > 0.f ? imageSize.x / imageSize.y : 1.f;
        gizmo.SetEnabled(!flying); // no handle grabs while flying

        // The gizmo writes the transform itself; the value from before this
        // frame lets EditorCommands record the change (Phase 20)
        const ComponentInfo* transform = m_commands ? m_commands->FindInfo("nox.Transform") : nullptr;
        const std::vector<unsigned char> before =
            transform ? m_commands->CaptureComponent(selected, *transform) : std::vector<unsigned char>();

        if (gizmo.Manipulate(m_scene, selected, camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect),
                             imageMin, imageSize)) {
            if (transform) {
                // A whole drag is one step. The key can't clash with the
                // Inspector's, which are 32-bit ImGui IDs.
                constexpr uint64_t kGizmoMergeKey = 1ull << 40;
                if (SceneGizmo::IsUsing()) {
                    m_commands->BeginMerge(kGizmoMergeKey);
                    m_gizmoMerging = true;
                }
                const char* label = gizmo.GetOperation() == SceneGizmo::Operation::Rotate ? "Rotate"
                                  : gizmo.GetOperation() == SceneGizmo::Operation::Scale  ? "Scale"
                                                                                          : "Move";
                m_commands->RecordComponentEdit(selected, *transform, before, label);
            }
            if (onTransformEdited) onTransformEdited(selected);
        }
    }

    // Released: the drag's step is complete
    if (m_gizmoMerging && !SceneGizmo::IsUsing()) {
        if (m_commands) m_commands->EndMerge();
        m_gizmoMerging = false;
    }

    // W also flies the camera: switch modes only when hovered and not flying
    if (m_hovered && !flying) gizmo.HandleShortcuts();
}

void SceneViewPanel::DrawGroupGizmo(const std::vector<EntityID>& group, const ImVec2& imageMin,
                                    const ImVec2& imageSize) {
    const bool flying = m_mouseCapture.IsActive();
    gizmo.SetEnabled(!flying);

    // Before a drag: every entity's transform, so the whole drag can be
    // recorded as one undo step when it ends
    const ComponentInfo* transform = m_commands ? m_commands->FindInfo("nox.Transform") : nullptr;
    if (!m_groupDragging) {
        m_groupBefore.clear();
        if (transform)
            for (const EntityID entity : group) m_groupBefore.push_back({entity, m_commands->CaptureComponent(entity, *transform)});
    }

    const float    aspect  = imageSize.y > 0.f ? imageSize.x / imageSize.y : 1.f;
    const EntityID primary = getSelected ? getSelected() : INVALID_ENTITY;
    if (gizmo.ManipulateGroup(m_scene, group, primary, camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect),
                              imageMin, imageSize))
        if (onTransformEdited)
            for (const EntityID entity : group) onTransformEdited(entity); // dirty, physics bodies while playing

    // Released: the drag becomes one step ("Move 3 entities")
    const bool dragging = SceneGizmo::IsUsing();
    if (m_groupDragging && !dragging && transform) {
        const char* verb = gizmo.GetOperation() == SceneGizmo::Operation::Rotate ? "Rotate"
                         : gizmo.GetOperation() == SceneGizmo::Operation::Scale  ? "Scale"
                                                                                 : "Move";
        m_commands->RecordComponentEdits(m_groupBefore, *transform,
                                         std::string(verb) + " " + std::to_string(group.size()) + " entities");
        m_groupBefore.clear();
    }
    m_groupDragging = dragging;
}

const std::vector<EntityID>& SceneViewPanel::SelectedEntities() const {
    if (getSelection) return getSelection();
    m_singleSelection.clear();
    if (getSelected)
        if (const EntityID selected = getSelected(); selected != INVALID_ENTITY) m_singleSelection.push_back(selected);
    return m_singleSelection;
}

void SceneViewPanel::DrawSceneOverlays() const {
    if (!m_renderer || !m_scene) return;

    // Every selected entity and its children, in one outline (Multi-select)
    if (const std::vector<EntityID>& selection = SelectedEntities(); !selection.empty() && m_meshes) {
        OutlineStyle style = outlineStyle;
        style.widthPixels *= nox::editor::GetDpiScale();

        // Materials as RenderSystem draws them (tint override included), so
        // the outline leaves out the same alpha-masked pixels (PBR step 6)
        SelectionOutline::ResolveMaterialFn resolveMaterial;
        if (m_materials && m_textures)
            resolveMaterial = [this](const AssetID& material, const uint32_t tintOverride) {
                Material resolved = m_materials->Resolve(material, m_textures);
                resolved.tint     = Math::CombineTint(resolved.tint, tintOverride);
                return resolved;
            };

        SelectionOutline::Draw(
            m_scene, [this](const AssetID& mesh) { return m_meshes->Get(mesh); }, m_renderer, selection, style,
            resolveMaterial);
    }

    // Then the shapes, and the icons last: an icon stays readable on top of a
    // selected mesh or a light's range lines
    DrawGizmoShapes();
    DrawShadowCascades();
    DrawColliders();
    DrawBillboards();
}

void SceneViewPanel::DrawGizmoShapes() const {
    namespace Gizmos = nox::editor::Gizmos;
    m_gizmoSelectedLines.clear();
    m_gizmoOtherLines.clear();

    // Every selected light and camera shows its shape (Multi-select)
    const std::vector<EntityID>& selection = SelectedEntities();
    for (const EntityID selected : selection) {
        if (selected == INVALID_ENTITY) continue;
        Gizmos::ShapesFor(m_scene, selected, m_gizmoShapes, m_gameViewAspect);
        for (const nox::editor::GizmoShape& shape : m_gizmoShapes) Gizmos::AppendLines(shape, m_gizmoSelectedLines);
    }

    // Every other light, when asked for
    if (BillboardSettings().alwaysShowLightRanges) {
        m_gizmoEntities.resize(m_scene->GetAllEntities(nullptr, 0));
        m_gizmoEntities.resize(m_gizmoEntities.empty() ? 0
                                   : m_scene->GetAllEntities(m_gizmoEntities.data(),
                                                             static_cast<uint32_t>(m_gizmoEntities.size())));
        for (const EntityID entity : m_gizmoEntities) {
            if (std::find(selection.begin(), selection.end(), entity) != selection.end()) continue;
            Gizmos::ShapesFor(m_scene, entity, m_gizmoShapes, m_gameViewAspect);
            for (const nox::editor::GizmoShape& shape : m_gizmoShapes)
                if (Gizmos::IsLight(shape)) Gizmos::AppendLines(shape, m_gizmoOtherLines);
        }
    }

    // Always visible, drawn through walls: a range is about what it reaches,
    // not what is in front of it. Warm yellow, the selection brighter
    const vec3 kSelected = {1.f, 0.85f, 0.35f};
    const vec3 kOther    = {0.55f, 0.47f, 0.2f};
    if (!m_gizmoOtherLines.empty())
        m_renderer->DrawDebugLines(m_gizmoOtherLines.data(), static_cast<uint32_t>(m_gizmoOtherLines.size()), kOther,
                                   false);
    if (!m_gizmoSelectedLines.empty())
        m_renderer->DrawDebugLines(m_gizmoSelectedLines.data(),
                                   static_cast<uint32_t>(m_gizmoSelectedLines.size()), kSelected, false);
}

void SceneViewPanel::DrawShadowCascades() const {
    if (!showShadowCascades) return;

    // The Game camera's cascades at the Game view's aspect, one colour each;
    // through walls, like the light ranges: they are about what they cover
    const uint32_t count = nox::editor::Gizmos::BuildShadowCascadeLines(m_scene, m_renderer, m_gameViewAspect,
                                                                        m_cascadeLines);
    for (uint32_t c = 0; c < count; ++c) {
        if (m_cascadeLines[c].empty()) continue;
        m_renderer->DrawDebugLines(m_cascadeLines[c].data(), static_cast<uint32_t>(m_cascadeLines[c].size()),
                                   nox::editor::Gizmos::kShadowCascadeColors[c], false);
    }
}

void SceneViewPanel::DrawColliders() const {
    if (!m_debugDraw) return;
    namespace Colliders = nox::editor::Colliders;

    // The Debug menu's physics overlay: on means every collider is shown
    const DebugDrawSettings* settings = m_debugDraw->GetSettings();
    const bool overlay = settings && settings->enabled && settings->physics;
    const bool playing = m_play && !m_play->IsEditing();

    Colliders::OtherFilter filter;
    if (settings) {
        filter.dynamic   = settings->physicsDynamic;
        filter.statics   = settings->physicsStatic;
        filter.kinematic = settings->physicsKinematic;
    }
    // In Play with the overlay on, only the selected colliders the overlay's
    // filter hides (it draws the rest itself): see Colliders::CollectForView
    Colliders::CollectForView(m_scene, SelectedEntities(), overlay, playing, filter, m_colliderBodies,
                              m_colliderEntities);
    if (!m_colliderBodies.empty())
        m_debugDraw->DrawBodies(m_colliderBodies.data(), static_cast<uint32_t>(m_colliderBodies.size()));
}

void SceneViewPanel::DrawBillboards() const {
    if (!m_iconAtlas.IsReady()) return;

    nox::editor::Billboards::Collect(m_scene, UserSettings::BillboardFilterFrom(BillboardSettings()), m_billboards);
    if (m_billboards.empty()) return;

    // Every selected entity's icon in the accent colour (Multi-select)
    nox::editor::Billboards::ToRendererItems(m_billboards, m_iconAtlas, m_iconAtlas.CellPixels(), SelectedEntities(),
                                             m_billboardItems);
    if (m_billboardItems.empty()) return;

    m_renderer->DrawBillboards(m_iconAtlas.Texture(), m_billboardItems.data(),
                               static_cast<uint32_t>(m_billboardItems.size()), BillboardSettings().hiddenAlpha);
}

void SceneViewPanel::ApplyCamera() const {
    if (!m_renderer) return;
    // With several views, SetCamera belongs after BeginView — each view has its own camera
    const float aspect = m_lastSize.y > 0.f ? m_lastSize.x / m_lastSize.y : 1.f;
    m_renderer->SetCamera(camera.GetViewMatrix(), camera.GetProjMatrix(aspect));
    // ...and its own view mode (BeginView reset it to Lit)
    m_renderer->SetViewMode(viewMode);
}