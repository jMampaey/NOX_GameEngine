#pragma once

#include "event_bus.hpp"
#include "event_payload.hpp"
#include "types.hpp"

/// @file
/// Physics event IDs and their payload structs (Physics triggers and a first attack, D3).
///
/// Engine-core range (1-15, see asset_events.hpp for the full table):
/// | ID  | Event |
/// |-----|-------|
/// | 1   | EVENT_ANIMATION_NOTIFY (animation_events.hpp) |
/// | 2-3 | Collisions (this file) |
/// | 4-5 | Reserved for triggers (this file, step 4) |
///
/// All of them are published by PhysicsSync on the main thread, inside the
/// fixed physics step, right after the world stepped and the entities were
/// moved: a subscriber sees this step's positions. So they fire before the
/// game's Update of the same frame, possibly several times per frame.

/// Two entities' colliders started touching.
///
/// Published once per pair when it starts touching, however many contact
/// points it has. A pair that comes to rest touching stays begun. Only
/// layers that collide (settings.Project.Collision) touch at all. A character
/// only touches dynamic bodies this way: standing on the floor is no
/// collision. Payload: CollisionEvent.
constexpr auto EVENT_COLLISION_BEGIN = EVENT_ID(2);

/// Two entities' colliders stopped touching.
///
/// Published once per pair that got an EVENT_COLLISION_BEGIN, when they part.
/// Not published when the session ends. Payload: CollisionEvent with
/// #CollisionEvent::point and #CollisionEvent::normal zero.
constexpr auto EVENT_COLLISION_END = EVENT_ID(3);

/// Payload of EVENT_COLLISION_BEGIN and EVENT_COLLISION_END.
///
/// Which entity is A is arbitrary: check both.
/// @code
/// const auto* hit = static_cast<const CollisionEvent*>(data);
/// if (hit->Involves(crate)) { const EntityID other = hit->Other(crate); ... }
/// @endcode
struct CollisionEvent {
    EntityID entityA = INVALID_ENTITY; ///< One entity.
    EntityID entityB = INVALID_ENTITY; ///< The other.
    vec3     point;  ///< Begin: world-space contact point on A's surface. End: zero.
    vec3     normal; ///< Begin: world-space contact normal, from A towards B. End: zero.

    /// @param entity An entity. @return True if it is A or B.
    [[nodiscard]] bool Involves(const EntityID entity) const { return entityA == entity || entityB == entity; }

    /// @param entity A or B. @return The other one; INVALID_ENTITY if @p entity is neither.
    [[nodiscard]] EntityID Other(const EntityID entity) const {
        if (entity == entityA) return entityB;
        if (entity == entityB) return entityA;
        return INVALID_ENTITY;
    }
};

static_assert(sizeof(CollisionEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "CollisionEvent too large");