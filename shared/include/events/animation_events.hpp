#pragma once

#include "asset_id.hpp"
#include "event_bus.hpp"
#include "event_payload.hpp"
#include "types.hpp"

#include <cstdint>

/// @file
/// Animation event IDs and their payload structs (Skeletal animation, step 3).
///
/// Engine-core range (1-15, see asset_events.hpp for the full table).

/// A notify in a playing clip was passed (D7).
///
/// Published on the main thread by AnimationSystem, during PlaySession's
/// animation update (after the game update, before the cameras), once per
/// notify passed. Only the clip playing or fading in fires; the clip being
/// faded out doesn't. Payload: AnimationNotifyEvent.
///
/// Compare the name with NoxNotifyHash (nox_anim.hpp):
/// @code
/// constexpr uint32_t kHit = NoxNotifyHash("Hit");
/// if (event->nameHash == kHit) { ... }
/// @endcode
constexpr auto EVENT_ANIMATION_NOTIFY = EVENT_ID(1);

/// Payload of EVENT_ANIMATION_NOTIFY.
struct AnimationNotifyEvent {
    EntityID entity{};        ///< The entity with the nox.Animator.
    uint32_t nameHash = 0;    ///< NoxNotifyHash of the notify's name.
    AssetID  clip;            ///< The clip the notify is in.
    float    time     = 0.f;  ///< The notify's time in the clip, in seconds.
};

static_assert(sizeof(AnimationNotifyEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AnimationNotifyEvent too large");