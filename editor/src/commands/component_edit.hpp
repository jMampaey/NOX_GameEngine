#pragma once

#include "i_scene.hpp"
#include "component_registry.hpp"

#include <vector>

// ── component_edit.hpp ─────────────────────────────────────────────────────
//
// The editing logic behind the Inspector's generic component sections
// (Phase 17, Step 4b), kept out of the ImGui code so it can be tested.
//
// The Inspector never edits a component in place. It copies the component,
// lets the widgets change the copy, and then Commit validates the copy and
// writes it back — so a value that breaks a component's Validate rule (e.g.
// Health.current > max) never reaches the scene, and the scene always stays
// in a state that saves and loads again.

namespace ComponentEdit {

    // Registered components the entity doesn't have yet, in registry order —
    // the "Add Component" list. Empty if the scene has no registry.
    std::vector<const ComponentInfo*> Addable(IScene& scene, EntityID entity);

    // Validates `edited` (a complete copy of the component, info.size bytes)
    // with the component's Validate and, if it passes, copies it into the
    // entity's component. Returns false and fills `error` when the value is
    // rejected or the entity doesn't have the component; the scene is then
    // unchanged.
    bool Commit(IScene& scene, EntityID entity, const ComponentInfo& info, const void* edited,
                ValidationError& error);

} // namespace ComponentEdit