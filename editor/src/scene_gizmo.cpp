#include "scene_gizmo.hpp"

#include "math.hpp"

#include <ImGuizmo.h>

bool SceneGizmo::Manipulate(IScene* scene, const EntityID entity, const mat4& view, const mat4& proj,
                            const ImVec2& imageMin, const ImVec2& imageSize) {
    if (!scene || entity == INVALID_ENTITY) return false;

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
    mat4 world;
    scene->GetWorldTransform(entity, &world);

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);
    ImGuizmo::Enable(m_enabled);

    ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
    if (m_operation == Operation::Rotate) operation = ImGuizmo::ROTATE;
    if (m_operation == Operation::Scale) operation = ImGuizmo::SCALE;

    // Scale is always along the entity's own axes
    const ImGuizmo::MODE mode =
        (m_space == Space::Local || m_operation == Operation::Scale) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;

    // Hold Ctrl to snap
    const float step    = m_operation == Operation::Rotate  ? rotateSnap
                        : m_operation == Operation::Scale   ? scaleSnap
                                                            : translateSnap;
    const float snap[3] = {step, step, step};
    const bool  snapping = ImGui::GetIO().KeyCtrl;

    if (!ImGuizmo::Manipulate(&viewCopy.m[0][0], &projCopy.m[0][0], operation, mode, &world.m[0][0], nullptr,
                              snapping ? snap : nullptr))
        return false;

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

namespace {
    constexpr const char* kSpaceLabels[] = {"World", "Local"};
    constexpr float       kButtonGap     = 2.f;  // between the three mode buttons
    constexpr float       kGroupGap      = 10.f; // before the World / Local toggle
}

float SceneGizmo::ControlsWidth() {
    const ImGuiStyle& style  = ImGui::GetStyle();
    auto              button = [&](const char* label) { return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.f; };

    // The toggle is sized for its wider label, so the row doesn't shift when it flips
    const float toggle = button(kSpaceLabels[0]) > button(kSpaceLabels[1]) ? button(kSpaceLabels[0])
                                                                            : button(kSpaceLabels[1]);
    return button("Move") + button("Rotate") + button("Scale") + kButtonGap * 2.f + kGroupGap + toggle;
}

void SceneGizmo::DrawControls() {
    ImGui::PushID(this);

    auto modeButton = [this](const char* label, const Operation op, const char* tooltip) {
        const bool active = m_operation == op;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(label)) m_operation = op;
        if (active) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
    };

    modeButton("Move", Operation::Translate, "Translate (W)");
    ImGui::SameLine(0.f, kButtonGap);
    modeButton("Rotate", Operation::Rotate, "Rotate (E)");
    ImGui::SameLine(0.f, kButtonGap);
    modeButton("Scale", Operation::Scale, "Scale (R) - always local");
    ImGui::SameLine(0.f, kGroupGap);

    const ImGuiStyle& style = ImGui::GetStyle();
    const float toggleWidth = ImGui::CalcTextSize(kSpaceLabels[0]).x > ImGui::CalcTextSize(kSpaceLabels[1]).x
                                  ? ImGui::CalcTextSize(kSpaceLabels[0]).x
                                  : ImGui::CalcTextSize(kSpaceLabels[1]).x;
    if (ImGui::Button(kSpaceLabels[m_space == Space::World ? 0 : 1], ImVec2(toggleWidth + style.FramePadding.x * 2.f, 0.f)))
        m_space = m_space == Space::World ? Space::Local : Space::World;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Gizmo axes: world or the entity's own. Hold Ctrl to snap");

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