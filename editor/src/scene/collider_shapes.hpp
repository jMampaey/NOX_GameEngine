#pragma once

#include "i_physics.hpp"
#include "types.hpp"

#include <vector>

struct IScene;

namespace nox::editor::Colliders {

    // ── Colliders in the Scene view (roadmap: Demo scene, step 0) ───────────
    //
    // Collider sizes come from the components, not the transform's scale, so
    // they need to be seen while placing them. In Edit mode there are no
    // physics bodies for the collider overlay to read (IPhysics::
    // GetDebugBodies), so the Scene view builds the same description from the
    // components and draws it with IDebugDraw::DrawBodies: same shapes, same
    // colours (triggers yellow).
    //
    // BodyFor follows PhysicsSync::Begin's rules, so what is drawn is what
    // Play will create:
    //   - only root entities (Play skips parented ones with a warning)
    //   - a character controller wins over a rigidbody, and either wins over a
    //     trigger (Play skips that trigger with a warning)
    //   - position and rotation from the transform, plus the component's
    //     offset turned with it; scale is ignored, as in Play
    // Pure functions, unit-tested without a renderer or physics.

    // Which motion types of the unselected colliders are shown: the overlay's
    // toggles (DebugDrawSettings::physicsDynamic, ...)
    struct OtherFilter {
        bool dynamic   = true;
        bool statics   = true;
        bool kinematic = true;

        [[nodiscard]] bool Shows(MotionType motion) const;
    };

    // The body Play would create for the entity, as GetDebugBodies reports
    // it. False (out untouched) for an entity Play makes no body for.
    bool BodyFor(IScene* scene, EntityID entity, DebugBodyInfo& out);

    // The selected entities' colliders always; with `others`, every other
    // entity's that the filter shows too. Selected ones come first. Clears
    // `out`; `scratch` is reused for the entity list.
    void Collect(IScene* scene, const std::vector<EntityID>& selection, const OtherFilter* others,
                 std::vector<DebugBodyInfo>& out, std::vector<EntityID>& scratch);

    // What the Scene view draws, from the overlay state (Debug > Show Debug
    // Drawing + Physics, with its motion filters) and whether the scene is
    // playing:
    //   - Edit mode, or the overlay off: Collect (the selection always; with
    //     the overlay, every other collider the filter shows)
    //   - Play with the overlay on: the overlay already draws every real body
    //     the filter shows, so only the selected colliders it hides; nothing
    //     else. The selection is always drawn, and never twice
    void CollectForView(IScene* scene, const std::vector<EntityID>& selection, bool overlay, bool playing,
                        const OtherFilter& filter, std::vector<DebugBodyInfo>& out, std::vector<EntityID>& scratch);

} // namespace nox::editor::Colliders