#pragma once

#include <imgui.h>

#include "group_transform.hpp"
#include "i_scene.hpp"
#include "types.hpp"

#include <vector>

// ── SceneGizmo ─────────────────────────────────────────────────────────────
// Translate / rotate / scale handles (ImGuizmo) for one entity or a group,
// drawn over a view image. Owns the gizmo's state (operation, space) and its
// toolbar, and writes edits back to the scene as LOCAL transforms.
//
// Used by the Scene view each frame, after the view image:
//
//   gizmo.SetEnabled(!flying);
//   if (gizmo.Manipulate(scene, selected, view, proj, imageMin, imageSize))
//       onTransformEdited(selected);          // dirty flag, physics body
//   ... gizmo.DrawControls() in the view's toolbar row ...
//   if (viewHovered && !flying) gizmo.HandleShortcuts();
//   if (!gizmo.IsCapturingMouse()) ... picking ...
//
// Several selected entities (Multi-select, step 5): ManipulateGroup instead,
// with the top-most selected entities. The handles sit at their average
// position (World: world axes; Local: the primary's rotation) and a drag
// moves, rotates or scales all of them around it (GroupTransform).
//
// Knows nothing about panels, selection or play mode — the caller decides
// which entities, when it's allowed, and what happens after an edit.
// ImGuizmo::BeginFrame() must run once per frame after ImGui::NewFrame().
class SceneGizmo {
public:
    enum class Operation { Translate, Rotate, Scale };
    enum class Space { Local, World };

    // Draws the handles for `entity` and applies a drag to it. True if the
    // entity's transform changed this frame. view / proj: the matrices the
    // image was rendered with; imageMin / imageSize: where it is on screen.
    bool Manipulate(IScene* scene, EntityID entity, const mat4& view, const mat4& proj, const ImVec2& imageMin,
                    const ImVec2& imageSize);

    // The same for a group: `group` are the top-most selected entities
    // (GroupTransform::TopMost), `primary` gives the axes in Local mode.
    // Between drags the pivot follows the group; during a drag it stays where
    // the drag started, and every entity is moved from where IT started.
    // True if the group's transforms changed this frame.
    bool ManipulateGroup(IScene* scene, const std::vector<EntityID>& group, EntityID primary, const mat4& view,
                         const mat4& proj, const ImVec2& imageMin, const ImVec2& imageSize);

    // Move / Rotate / Scale buttons and the World / Local toggle, as one row
    // at the current cursor position (the caller places it, e.g. in a toolbar)
    void DrawControls();

    // Width DrawControls will take, for right-aligning it in a toolbar
    [[nodiscard]] static float ControlsWidth();

    // W / E / R. Call only when the view is hovered and the camera isn't
    // flying (W also flies the camera)
    void HandleShortcuts();

    // False while flying: handles are drawn but can't be grabbed
    void SetEnabled(bool enabled) { m_enabled = enabled; }

    // Mouse is over a handle or dragging one: a click there isn't a pick
    [[nodiscard]] bool IsCapturingMouse() const;

    // A handle is being dragged right now. True from the first frame of a
    // drag to the last, so the caller can make the whole drag one undo step.
    [[nodiscard]] static bool IsUsing();

    [[nodiscard]] Operation GetOperation() const { return m_operation; }
    void SetOperation(const Operation op) { m_operation = op; }
    [[nodiscard]] Space GetSpace() const { return m_space; }
    void SetSpace(const Space space) { m_space = space; }

    // Snap steps while Ctrl is held
    float translateSnap = 0.5f;  // units
    float rotateSnap    = 15.f;  // degrees
    float scaleSnap     = 0.1f;

private:
    // ImGuizmo on `matrix` (in / out), with this gizmo's operation, space
    // and snapping. True if a handle changed it.
    bool RunImGuizmo(const mat4& view, const mat4& proj, const ImVec2& imageMin, const ImVec2& imageSize,
                     mat4& matrix) const;

    Operation m_operation = Operation::Translate;
    Space     m_space     = Space::World;
    bool      m_enabled   = true;

    // Group drag: the entities and the pivot as they were when it started,
    // and the pivot ImGuizmo is editing
    std::vector<GroupTransform::Start> m_groupStart;
    mat4                               m_groupStartPivot;
    mat4                               m_groupPivot;
};