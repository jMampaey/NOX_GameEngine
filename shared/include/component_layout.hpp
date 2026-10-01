#pragma once

#include "i_scene.hpp"
#include "component_registry.hpp"
#include "log.hpp"

// ── component_layout.hpp ───────────────────────────────────────────────────
//
// After a game.dll hot reload (Phase 17, Step 3) the scene still holds every
// game component as plain bytes. If the new DLL changed a component's struct,
// those bytes no longer match it. This removes such types from the scene —
// every registered type whose scene pool has a different size or alignment.
//
// Values are lost for now; Step 6 replaces this with a save/restore that
// matches fields by name. Types that are no longer registered at all are kept
// untouched (nothing can read them, and a later build may bring them back).
//
// Returns the number of component TYPES removed. Called by ScriptingModule
// after the new game.dll's Init has registered its components.

inline uint32_t DropMismatchedComponentTypes(IScene& scene, const ComponentRegistry& registry) {
    uint32_t dropped = 0;
    for (uint32_t i = 0; i < registry.Count(); ++i) {
        const ComponentInfo* info = registry.At(i);

        uint32_t size      = 0;
        uint32_t alignment = 0;
        if (!scene.GetComponentLayout(info->id, &size, &alignment)) continue;
        if (size == info->size && alignment == info->alignment) continue;

        const uint32_t removed = scene.RemoveComponentType(info->id);
        Log::Warning("Component '{}' changed layout ({} -> {} bytes): removed it from {} entit{}",
                     info->name, size, info->size, removed, removed == 1 ? "y" : "ies");
        ++dropped;
    }
    return dropped;
}