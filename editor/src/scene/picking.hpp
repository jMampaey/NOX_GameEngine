#pragma once

#include <functional>

#include "asset_id.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── Picking ────────────────────────────────────────────────────────────────
// Select an entity by clicking it in the Scene view: a ray from the camera
// through the mouse, tested against every mesh entity's bounding box.
//
//   const Ray ray = Picking::RayFromViewport(ndcX, ndcY, view, proj);
//   const EntityID hit = Picking::PickEntity(scene, ray, bounds);
//
// The test is done in each entity's LOCAL space (the ray goes through the
// inverse world matrix), so the box follows the entity's rotation and scale
// exactly — an oriented box, not a loose world-space one. Bounds come from a
// callback so this has no renderer dependency and is unit-testable.
//
// Pure functions, no state, no ImGui.
//
// Hierarchies (2026-10-09): what a click SELECTS is not always what the ray
// hit. Like Unity's prefabs and Unreal's actors -> components, the first
// click selects the top-most ancestor of the hit entity, and each further
// click on it goes one level deeper towards the hit; Alt+click selects the
// hit itself. SelectInHierarchy is that rule.

struct Ray {
    vec3 origin;
    vec3 direction; // unit length
};

namespace Picking {

    // Mesh asset → object-space bounds. False if the mesh isn't loaded
    // (such entities can't be picked).
    using BoundsFn = std::function<bool(const AssetID& mesh, vec3* outMin, vec3* outMax)>;

    // World-space ray through a point of the view. ndc: -1..1, x right, y UP
    // (so the top of the image is +1). view / proj: the matrices the view was
    // rendered with (row-major, D3D depth 0..1).
    Ray RayFromViewport(float ndcX, float ndcY, const mat4& view, const mat4& proj);

    // Slab test. True if the ray hits the box at a distance >= 0; *outT is that
    // distance along the ray (0 when the origin is inside the box).
    // `direction` doesn't have to be unit length: t is in units of it.
    bool IntersectAABB(const vec3& origin, const vec3& direction, const vec3& boxMin, const vec3& boxMax, float* outT);

    // Closest entity whose mesh bounds the ray hits, or INVALID_ENTITY.
    // *outDistance (optional) is the world-space distance to the hit.
    EntityID PickEntity(IScene* scene, const Ray& ray, const BoundsFn& bounds, float* outDistance = nullptr);

    // Which entity a click on `hit` selects, given the current selection:
    //   - direct (Alt+click): `hit` itself
    //   - the selection is an ancestor of `hit`: the next entity down the
    //     path to `hit` (drill down one level)
    //   - otherwise, or the selection IS `hit`: the root of `hit`'s
    //     hierarchy (the next click starts drilling again)
    // A root entity without children always selects itself; INVALID_ENTITY
    // (empty space) stays INVALID_ENTITY.
    EntityID SelectInHierarchy(IScene* scene, EntityID hit, EntityID selected, bool direct);

} // namespace Picking