#include "scene_gizmo.hpp"

#include "editor_icons.hpp"
#include "editor_theme.hpp"
#include "math.hpp"

#include <ImGuizmo.h>

#include <format>

bool SceneGizmo::RunImGuizmo(const mat4& view, const mat4& proj, const ImVec2& imageMin, const ImVec2& imageSize,
                             mat4& matrix) const {
    // mat4 is row-major for row vectors: the memory layout ImGuizmo expects
    // (translation in [12..14]). ImGuizmo takes non-const pointers.
    //
    // Handedness: ImGuizmo assumes a right-handed view, where the camera looks
    // down -Z in view space. Ours is left-handed (D3D): the camera looks down
    // +Z. ImGuizmo reads the camera's facing from the view matrix to decide
    // which half of each rotation ring faces the camera and which handles to
    // hide, so with our matrices the rings' visible halves didn't match the
    // part you could actually grab. Flip view-space Z on both matrices with
    // D = diag(1, 1, -1, 1): view * D gives ImGuizmo a right-handed view, and
    // D * proj undoes the flip, so view * D * D * proj == view * proj — every
    // point still lands on the same pixel.
    mat4 viewCopy = view;
    mat4 projCopy = proj;
    for (int r = 0; r < 4; ++r) viewCopy.m[r][2] = -viewCopy.m[r][2]; // view * D: negate column 2
    for (int c = 0; c < 4; ++c) projCopy.m[2][c] = -projCopy.m[2][c]; // D * proj: negate row 2

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);
    ImGuizmo::Enable(m_enabled);

    ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
    if (m_operation == Operation::Rotate) operation = ImGuizmo::ROTATE;
    if (m_operation == Operation::Scale) operation = ImGuizmo::SCALE;

    // Scale is always along the matrix's own axes
    const ImGuizmo::MODE mode =
        (m_space == Space::Local || m_operation == Operation::Scale) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;

    // Hold Ctrl to snap
    const float step    = m_operation == Operation::Rotate  ? rotateSnap
                        : m_operation == Operation::Scale   ? scaleSnap
                                                            : translateSnap;
    const float snap[3] = {step, step, step};
    const bool  snapping = ImGui::GetIO().KeyCtrl;

    return ImGuizmo::Manipulate(&viewCopy.m[0][0], &projCopy.m[0][0], operation, mode, &matrix.m[0][0], nullptr,
                                snapping ? snap : nullptr);
}

bool SceneGizmo::Manipulate(IScene* scene, const EntityID entity, const mat4& view, const mat4& proj,
                            const ImVec2& imageMin, const ImVec2& imageSize) {
    if (!scene || entity == INVALID_ENTITY) return false;

    mat4 world;
    scene->GetWorldTransform(entity, &world);
    if (!RunImGuizmo(view, proj, imageMin, imageSize, world)) return false;

    // World → local: world = local * parentWorld (row vectors), so
    // local = world * inverse(parentWorld)
    mat4 local = world;
    if (const EntityID parent = scene->GetParent(entity); parent != INVALID_ENTITY) {
        mat4 parentWorld;
        scene->GetWorldTransform(parent, &parentWorld);
        local = Math::MatMul(world, Math::Inverse(parentWorld));
    }

    vec3 position, rotation, scale;
    Math::DecomposeTRS(local, &position, &rotation, &scale);

    // Only write what this operation changes, so float noise from the
    // decomposition never creeps into the other fields
    switch (m_operation) {
        case Operation::Translate: scene->SetLocalPosition(entity, position); break;
        case Operation::Rotate:    scene->SetLocalRotation(entity, rotation); break;
        case Operation::Scale:     scene->SetLocalScale(entity, scale); break;
    }
    return true;
}

bool SceneGizmo::ManipulateGroup(IScene* scene, const std::vector<EntityID>& group, const EntityID primary,
                                 const mat4& view, const mat4& proj, const ImVec2& imageMin,
                                 const ImVec2& imageSize) {
    if (!scene || group.empty()) return false;

    // Between drags (ImGuizmo isn't dragging yet, also on a drag's first
    // frame, before Manipulate grabs it): the group and its pivot as they
    // are now. During a drag they stay fixed, so nothing drifts.
    if (!ImGuizmo::IsUsing()) {
        m_groupStart = GroupTransform::Capture(scene, group);
        mat4        orientation;
        const mat4* axes = nullptr;
        if (m_space == Space::Local && primary != INVALID_ENTITY) {
            scene->GetWorldTransform(primary, &orientation);
            axes = &orientation;
        }
        m_groupStartPivot = GroupTransform::PivotFrame(GroupTransform::Pivot(scene, group), axes);
        m_groupPivot      = m_groupStartPivot;
    }

    if (!RunImGuizmo(view, proj, imageMin, imageSize, m_groupPivot)) return false;

    // A move only changes positions; a rotation or scale around the pivot
    // also moves every entity that isn't at the pivot
    const bool rotate = m_operation == Operation::Rotate;
    const bool scale  = m_operation == Operation::Scale;
    GroupTransform::Apply(scene, m_groupStart, GroupTransform::Delta(m_groupStartPivot, m_groupPivot), true, rotate,
                          scale);
    return true;
}

namespace {
    constexpr const char* kSpaceLabels[] = {"World", "Local"};
    constexpr float       kButtonGap     = 2.f;  // between the three mode buttons
    constexpr float       kGroupGap      = 10.f; // before the World / Local toggle

    // With the icon font every control is a frame-height square holding one
    // icon (Unreal's viewport toolbar); without it, text buttons
    bool UseIcons() { return nox::editor::IconsLoaded(); }

    float TextButtonWidth(const char* label) {
        return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.f;
    }

    // A square icon button, or a text button of `width` (0 = fit the text)
    bool ControlButton(const char* icon, const char* text, const float width = 0.f) {
        if (UseIcons()) {
            const float side = ImGui::GetFrameHeight();
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0.f, ImGui::GetStyle().FramePadding.y});
            const bool pressed = ImGui::Button(std::format("{}##{}", icon, text).c_str(), {side, side});
            ImGui::PopStyleVar();
            return pressed;
        }
        return ImGui::Button(text, {width, 0.f});
    }
}

float SceneGizmo::ControlsWidth() {
    if (UseIcons()) return ImGui::GetFrameHeight() * 4.f + kButtonGap * 2.f + kGroupGap;

    // The toggle is sized for its wider label, so the row doesn't shift when it flips
    const float toggle = TextButtonWidth(kSpaceLabels[0]) > TextButtonWidth(kSpaceLabels[1])
                             ? TextButtonWidth(kSpaceLabels[0])
                             : TextButtonWidth(kSpaceLabels[1]);
    return TextButtonWidth("Move") + TextButtonWidth("Rotate") + TextButtonWidth("Scale") + kButtonGap * 2.f +
           kGroupGap + toggle;
}

void SceneGizmo::DrawControls() {
    namespace EditorIcons = nox::editor::EditorIcons;
    ImGui::PushID(this);

    auto modeButton = [this](const char* icon, const char* label, const Operation op, const char* tooltip) {
        const bool active = m_operation == op;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ControlButton(icon, label)) m_operation = op;
        if (active) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
    };

    modeButton(EditorIcons::Move, "Move", Operation::Translate, "Move (W)");
    ImGui::SameLine(0.f, kButtonGap);
    modeButton(EditorIcons::Rotate, "Rotate", Operation::Rotate, "Rotate (E)");
    ImGui::SameLine(0.f, kButtonGap);
    modeButton(EditorIcons::Scale, "Scale", Operation::Scale, "Scale (R) - always local");
    ImGui::SameLine(0.f, kGroupGap);

    // World / Local: globe or box, sized for the wider text label without icons
    const bool  world       = m_space == Space::World;
    const float toggleWidth = TextButtonWidth(kSpaceLabels[0]) > TextButtonWidth(kSpaceLabels[1])
                                  ? TextButtonWidth(kSpaceLabels[0])
                                  : TextButtonWidth(kSpaceLabels[1]);
    if (ControlButton(world ? EditorIcons::World : EditorIcons::Local, kSpaceLabels[world ? 0 : 1], toggleWidth))
        m_space = world ? Space::Local : Space::World;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s axes - click for %s. Hold Ctrl to snap", world ? "World" : "Local",
                          world ? "the entity's own" : "world");

    ImGui::PopID();
}

void SceneGizmo::HandleShortcuts() {
    if (ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_operation = Operation::Translate;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_operation = Operation::Rotate;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_operation = Operation::Scale;
}

bool SceneGizmo::IsCapturingMouse() const { return ImGuizmo::IsOver() || ImGuizmo::IsUsing(); }

bool SceneGizmo::IsUsing() { return ImGuizmo::IsUsing(); }