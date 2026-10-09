#pragma once

#include "entity_uuid.hpp"

// ── Entity drag and drop (Phase 29) ────────────────────────────────────────
// An entity dragged from the Scene Tree, dropped on an entity field
// (EntityRef) in the Inspector. Carries the entity's UUID, not its EntityID:
// that is what the field stores, and it stays right if the scene is
// restored while the drag is in flight.

inline constexpr const char* kEntityPayloadType = "NOX_ENTITY";

struct EntityDragPayload {
    EntityUUID uuid;
};