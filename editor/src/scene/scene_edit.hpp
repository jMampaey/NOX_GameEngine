#pragma once

#include "i_scene.hpp"
#include "scene_serializer.hpp"

#include <vector>

// ── SceneEdit ──────────────────────────────────────────────────────────────
//
// The scene tree's editing operations, kept out of the ImGui code so they can
// be unit-tested. All of them keep sibling order consistent: a new entity is
// placed after its existing siblings.
//
// Main thread only; the caller marks the scene document dirty.

namespace SceneEdit {

    // Create an entity as the last child of parent (INVALID_ENTITY = a root)
    EntityID CreateEntity(IScene* scene, const char* name, EntityID parent = INVALID_ENTITY);

    // Delete an entity AND all of its descendants (children first). This is
    // what the editor's Delete does; IScene::DestroyEntity alone would move
    // the children up to the deleted entity's parent instead.
    // The remaining siblings are renumbered 0..n-1, so sibling orders never
    // have gaps (or, after a later create, duplicates). Returns the number of
    // entities deleted.
    uint32_t DeleteSubtree(IScene* scene, EntityID root);

    // True if entity is root or one of its descendants
    bool IsInSubtree(IScene* scene, EntityID root, EntityID entity);

    // Copy an entity and its descendants — components, transforms, names —
    // as the last child of the original's parent (or the last root). Materials
    // are assets referenced by ID, so the copy shares them. An entity reference
    // to something inside the subtree points at its copy; any other reference
    // stays as it is. Returns the copy's root, or INVALID_ENTITY on failure.
    // copies (optional): the original and new UUID of every entity is added.
    EntityID Duplicate(IScene* scene, EntityID entity, SceneSerializer::EntityUUIDMap* copies = nullptr);

    // Copy several subtrees as one group: references between them point at the
    // copies too. No entry may be inside another one. Returns the copies' roots
    // in the same order; on failure none are left and the list is empty.
    std::vector<EntityID> DuplicateAll(IScene* scene, const std::vector<EntityID>& roots);

    // Give an entity a material asset (Phase 19, Step 6: dropped from the
    // Content Browser). Its tint override is kept — only the material changes —
    // and an entity without nox.Material gets one. False, changing nothing, for
    // an invalid material or entity (an invalid material would REMOVE the
    // component, which is not what a drop means).
    bool AssignMaterial(IScene* scene, EntityID entity, const AssetID& material);

} // namespace SceneEdit