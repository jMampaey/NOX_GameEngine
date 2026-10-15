#pragma once

#include "i_scene.hpp"
#include "component_registry.hpp"
#include "log.hpp"

/// @file
/// Removes component types whose layout changed after a game.dll hot reload.

/// Removes every component type whose scene pool no longer matches its registered layout.
///
/// After a game.dll hot reload the scene still holds every game component as
/// plain bytes. If the new DLL changed a component's struct, those bytes no
/// longer match it. This removes such types from the scene: every registered
/// type whose pool has a different size or alignment. Each removal is logged
/// as a warning.
///
/// Types that are no longer registered at all are kept untouched: nothing can
/// read them, and a later build may bring them back.
///
/// Called by the scripting module after the new game.dll's Init has
/// registered its components.
///
/// A safety net, normally finding nothing: before the old game.dll unloads,
/// the host's snapshot (SceneSerializer::SnapshotComponents) already removes
/// every game type, and RestoreComponents brings the values back by field
/// name. This catches a host that reloads without that snapshot (and tests);
/// what it drops is lost.
///
/// @param scene    Scene to clean up.
/// @param registry Registry holding the new layouts.
/// @return Number of component types removed.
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