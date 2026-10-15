#pragma once

#include "i_scene.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

// ── Selection ──────────────────────────────────────────────────────────────
// The editor's selected entities (roadmap: Multi-select). One instance, owned
// by EditorUI and shared by the Scene Tree, the Scene view and the Inspector.
//
// An ordered list of EntityIDs (in the order they were added) plus a primary:
// the entity clicked last. The gizmo is drawn at the primary and the
// Inspector shows it. No ImGui here: the panels turn clicks into calls.
//
//   Set(e)          click             only e, e is primary
//   Toggle(e)       Ctrl+click        add or remove e; added e becomes primary
//   Add(e)          Shift+click (view) add e (no-op if present), e becomes primary
//   SelectRange()   Shift+click (tree) the rows between the primary and e
//   SetAll()        Ctrl+A            every entity given
//   Clear()         Escape / empty    nothing
//   Prune(scene)    every frame       drops entities that no longer exist
//
// EntityIDs, not UUIDs: Play / Stop, opening a scene and undo of a delete
// already clear or rebuild the selection, so nothing has to survive them.
class Selection {
public:
    void Set(EntityID entity);
    void Add(EntityID entity);
    // Adds the entity if absent (it becomes primary), removes it if present.
    // Removing the primary makes the last remaining entry primary.
    void Toggle(EntityID entity);
    void Remove(EntityID entity);
    void Clear();

    // Selects the entities from the primary to `clicked`, inclusive, in the
    // order of `order` (the tree's visible rows). The primary stays the
    // anchor of the range, so Shift+clicking again re-ranges from it, and
    // `clicked` becomes primary only when there is no anchor in `order`
    // (then only `clicked` is selected). Replaces the current selection.
    void SelectRange(EntityID clicked, const std::vector<EntityID>& order);

    // Replaces the selection with `entities`; the last one becomes primary.
    void SetAll(const std::vector<EntityID>& entities);

    // A click in the Scene Tree on a row: Ctrl toggles, Shift selects the
    // range in `order` (the visible rows), neither selects only that row.
    // Ctrl wins over Shift.
    void ClickRow(EntityID entity, bool ctrl, bool shift, const std::vector<EntityID>& order);

    // A click in the Scene view (the picked entity, or INVALID_ENTITY for
    // empty space): Ctrl toggles, Shift adds, neither selects only it. Empty
    // space clears the selection, but not with Ctrl or Shift held (a missed
    // click while building a selection shouldn't throw it away).
    void Click(EntityID entity, bool ctrl, bool shift);

    // Drops entities the scene no longer knows (no UUID). If the primary
    // goes, the last remaining entry becomes primary.
    // Returns true if anything was removed.
    bool Prune(IScene* scene);

    [[nodiscard]] bool     Contains(EntityID entity) const;
    [[nodiscard]] bool     IsEmpty() const { return m_entities.empty(); }
    [[nodiscard]] size_t   Count() const { return m_entities.size(); }
    [[nodiscard]] EntityID Primary() const { return m_primary; }
    [[nodiscard]] const std::vector<EntityID>& Entities() const { return m_entities; }

    // The selected entities without a selected ancestor, in selection
    // order: what Delete, Duplicate, reparent and the group gizmo act on, so
    // a selected child moves or is deleted with its parent, not twice.
    [[nodiscard]] std::vector<EntityID> TopMost(IScene* scene) const;

private:
    std::vector<EntityID> m_entities;
    EntityID              m_primary = INVALID_ENTITY;
    EntityID              m_anchor  = INVALID_ENTITY; // Shift+click range start in the tree
};