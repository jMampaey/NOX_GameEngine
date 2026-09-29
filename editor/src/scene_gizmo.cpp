#include "scene_gizmo.hpp"

#include "math.hpp"

#include <ImGuizmo.h>

bool SceneGizmo::Manipulate(IScene* scene, const EntityID entity, const mat4& view, const mat4& proj,
                            const ImVec2& imageMin, const ImVec2& imageSize) {
    if (!scene || entity == INVALID_ENTITY) return false;

    // mat4 is row-major for row vectors: the memory layout ImGuizmo expects
    // (translation in [12..14]). ImGuizmo takes non-const pointers
    mat4 viewCopy = view;
    mat4 projCopy = proj;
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

void SceneGizmo::DrawToolbar(const ImVec2& imageMin) {
    // A compact row over the image's top-left corner. The cursor is NOT put
    // back afterwards: the old position (below the image) lies past the
    // window's content, and ImGui asserts in End() when SetCursorScreenPos
    // leaves the cursor there without an item. Leaving it on the toolbar row,
    // inside the image, is safe — so call this after everything that relies
    // on the cursor following the image.
    ImGui::SetCursorScreenPos(ImVec2(imageMin.x + 8.f, imageMin.y + 8.f));
    ImGui::PushID(this);

    auto modeButton = [this](const char* label, const Operation op, const char* tooltip) {
        const bool active = m_operation == op;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(label)) m_operation = op;
        if (active) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltip);
        ImGui::SameLine(0.f, 2.f);
    };

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.f);
    modeButton("Move", Operation::Translate, "Translate (W)");
    modeButton("Rotate", Operation::Rotate, "Rotate (E)");
    modeButton("Scale", Operation::Scale, "Scale (R) - always local");
    ImGui::SameLine(0.f, 10.f);
    if (ImGui::Button(m_space == Space::World ? "World" : "Local"))
        m_space = m_space == Space::World ? Space::Local : Space::World;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Gizmo axes: world or the entity's own. Hold Ctrl to snap");
    ImGui::PopStyleVar();

    ImGui::PopID();
}

void SceneGizmo::HandleShortcuts() {
    if (ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_operation = Operation::Translate;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_operation = Operation::Rotate;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_operation = Operation::Scale;
}

bool SceneGizmo::IsCapturingMouse() const { return ImGuizmo::IsOver() || ImGuizmo::IsUsing(); }