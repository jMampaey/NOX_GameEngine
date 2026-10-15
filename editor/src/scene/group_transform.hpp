#pragma once

#include "i_scene.hpp"
#include "types.hpp"

#include <vector>

// ── GroupTransform ─────────────────────────────────────────────────────────
// The maths behind moving, rotating and scaling several entities with one
// gizmo (roadmap: Multi-select, step 5). No ImGui: SceneGizmo drives it and
// the tests call it directly.
//
// The gizmo edits a virtual PIVOT transform at the group's centre. At the
// start of a drag every entity's world matrix and the pivot are captured;
// every frame the pivot's change since then,
//
//     delta = inverse(startPivot) * currentPivot     (row vectors)
//
// is applied to each captured world matrix (world' = world * delta), and the
// result is turned back into a local transform under the entity's parent.
// Always from the captured start, never from last frame's result, so nothing
// drifts over a long drag.
//
// Only the top-most entities are moved (TopMost): a child of a moved parent
// follows its parent and must not be moved twice. A parent that is rotated
// and non-uniformly scaled can't be matched exactly by a TRS local
// transform (shear is lost), as with the single-entity gizmo.
namespace GroupTransform {

    // One entity's world matrix when the drag started
    struct Start {
        EntityID entity = INVALID_ENTITY;
        mat4     world;
    };

    // The entries without an ancestor in the list, valid and distinct, in
    // the order given
    std::vector<EntityID> TopMost(IScene* scene, const std::vector<EntityID>& entities);

    // The average of the entities' world positions; {0,0,0} for none
    vec3 Pivot(IScene* scene, const std::vector<EntityID>& entities);

    // A pivot matrix at `position`: world axes, or the rotation of
    // `orientation` (its scale removed) when it is given — the primary's
    // world matrix in Local mode
    mat4 PivotFrame(const vec3& position, const mat4* orientation = nullptr);

    // How the pivot changed: inverse(start) * current
    mat4 Delta(const mat4& startPivot, const mat4& currentPivot);

    // Every entity's world matrix now
    std::vector<Start> Capture(IScene* scene, const std::vector<EntityID>& entities);

    // world' = start.world * delta for each, written as local position /
    // rotation / scale under the entity's current parent. Only the fields
    // asked for are written, so float noise from the decomposition doesn't
    // creep into the others (a move writes positions only).
    void Apply(IScene* scene, const std::vector<Start>& starts, const mat4& delta, bool writePosition,
               bool writeRotation, bool writeScale);

} // namespace GroupTransform