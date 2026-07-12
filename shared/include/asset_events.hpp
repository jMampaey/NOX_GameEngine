#pragma once

#include "event_bus.hpp"

// ── Asset events ───────────────────────────────────────────────────────────
//
// Central header for asset-pipeline EventIDs and their payload structs.
// Include this wherever you Subscribe or Publish asset events.
//
// EventID allocation — keep in sync with other event headers:
//   1–15  reserved for engine core events
//   16–31 asset pipeline events (this file)
//   32+   game-specific events

// Fired by AssetWatcher after a .obj is cooked successfully.
// Payload: AssetUpdatedEvent
constexpr auto EVENT_ASSET_UPDATED = EVENT_ID(16);

struct AssetUpdatedEvent {
    char path[256]; // Absolute path to the cooked .noxmesh file
};