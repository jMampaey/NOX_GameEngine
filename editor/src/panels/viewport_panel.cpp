#include "viewport_panel.hpp"
#include "panel_utils.hpp"
#include "play_toolbar.hpp"
#include "math.hpp"
#include "picking.hpp"
#include "selection_outline.hpp"
#include "editor_theme.hpp"

void ViewportPanel::Draw() {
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

    // Same toolbar as the Game view, plus the gizmo controls on the right
    PlayToolbar::Draw(m_play, [this] { gizmo.DrawControls(); }, SceneGizmo::ControlsWidth());

    // Fixed aspect ratio: black bars fill the rest; the render target (and the
    // camera's aspect) use only the image's size
    const PanelUtils::ViewRect rect = PanelUtils::BeginLetterbox();
    const ImVec2               size = rect.size;
    m_lastSize = size;

    if (m_offscreenSrv.ptr != 0) {
        ImGui::Image(m_offscreenSrv.ptr, size);
        const ImVec2 imageMin     = ImGui::GetItemRectMin();
        const ImVec2 imageMax     = ImGui::GetItemRectMax();
        const bool   imageHovered = ImGui::IsItemHovered();

        DrawDebugLabels(imageMin, size);
        DrawGizmo(imageMin, size);          // before picking: a click on a handle isn't a pick
        HandlePicking(imageMin, size, imageHovered);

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

void ViewportPanel::Update(const float deltaTime) {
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

void ViewportPanel::HandlePicking(const ImVec2& imageMin, const ImVec2& imageSize, const bool imageHovered) {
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

    // Mouse → NDC of the image (-1..1, y up)
    const ImVec2 mouse = ImGui::GetMousePos();
    const float  ndcX  = (mouse.x - imageMin.x) / imageSize.x * 2.f - 1.f;
    const float  ndcY  = 1.f - (mouse.y - imageMin.y) / imageSize.y * 2.f;

    // The same matrices the Scene view was rendered with
    const float aspect = imageSize.y > 0.f ? imageSize.x / imageSize.y : 1.f;
    const Ray   ray    = Picking::RayFromViewport(ndcX, ndcY, camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect));

    const auto bounds = [this](const AssetID& mesh, vec3* outMin, vec3* outMax) {
        const MeshHandle handle = m_meshes->Get(mesh);
        return handle != INVALID_MESH && m_renderer->GetMeshBounds(handle, outMin, outMax);
    };

    onEntityPicked(Picking::PickEntity(m_scene, ray, bounds));
}

void ViewportPanel::DrawGizmo(const ImVec2& imageMin, const ImVec2& imageSize) {
    const bool flying = m_mouseCapture.IsActive();

    // Handles for the selection, with the matrices the view was rendered with
    if (const EntityID selected = getSelected ? getSelected() : INVALID_ENTITY; selected != INVALID_ENTITY) {
        const float aspect = imageSize.y > 0.f ? imageSize.x / imageSize.y : 1.f;
        gizmo.SetEnabled(!flying); // no handle grabs while flying
        if (gizmo.Manipulate(m_scene, selected, camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect),
                             imageMin, imageSize) &&
            onTransformEdited)
            onTransformEdited(selected);
    }

    // W also flies the camera: switch modes only when hovered and not flying
    if (m_hovered && !flying) gizmo.HandleShortcuts();
}

void ViewportPanel::DrawSceneOverlays() const {
    if (!m_renderer || !m_scene || !m_meshes) return;

    const EntityID selected = getSelected ? getSelected() : INVALID_ENTITY;
    if (selected == INVALID_ENTITY) return;

    OutlineStyle style = outlineStyle;
    style.widthPixels *= nox::editor::GetDpiScale();

    SelectionOutline::Draw(
        m_scene, [this](const AssetID& mesh) { return m_meshes->Get(mesh); }, m_renderer, selected, style);
}

void ViewportPanel::ApplyCamera() const {
    if (!m_renderer) return;
    // With several views, SetCamera belongs after BeginView — each view has its own camera
    const float aspect = m_lastSize.y > 0.f ? m_lastSize.x / m_lastSize.y : 1.f;
    m_renderer->SetCamera(camera.GetViewMatrix(), camera.GetProjMatrix(aspect));
}

void ViewportPanel::DrawDebugLabels(const ImVec2& imageMin, const ImVec2& imageSize) const {
    if (!m_debugDraw || imageSize.x < 1.f || imageSize.y < 1.f) return;

    uint32_t count = 0;
    const DebugLabel* labels = m_debugDraw->GetLabels(&count);
    if (!labels || count == 0) return;

    // Same view/projection the renderer received in Update()
    const float aspect  = imageSize.x / imageSize.y;
    const mat4  viewProj = Math::MatMul(camera.GetViewMatrix(), EditorCamera::GetProjMatrix(aspect));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (uint32_t i = 0; i < count; ++i) {
        const DebugLabel& label = labels[i];
        const vec3&       p     = label.position;
        const mat4&       m     = viewProj;

        // Row-vector projection, matching mul(float4(p, 1), VP) in the shaders
        const float cx = p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0];
        const float cy = p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1];
        const float cz = p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2];
        const float cw = p.x * m.m[0][3] + p.y * m.m[1][3] + p.z * m.m[2][3] + m.m[3][3];
        if (cw <= 1e-4f) continue; // behind the camera

        const float nx = cx / cw, ny = cy / cw, nz = cz / cw;
        if (nx < -1.f || nx > 1.f || ny < -1.f || ny > 1.f || nz < 0.f || nz > 1.f) continue;

        const ImVec2 textSize = ImGui::CalcTextSize(label.text);
        const ImVec2 pos = {
            imageMin.x + (nx * 0.5f + 0.5f) * imageSize.x - textSize.x * 0.5f, // centred horizontally
            imageMin.y + (0.5f - ny * 0.5f) * imageSize.y - textSize.y * 0.5f,
        };

        const ImU32 color = ImGui::ColorConvertFloat4ToU32({label.color.x, label.color.y, label.color.z, 1.f});
        drawList->AddText({pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 200), label.text); // drop shadow
        drawList->AddText(pos, color, label.text);
    }
}