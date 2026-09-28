#pragma once

#include "event_bus.hpp"
#include "event_payload.hpp"
#include "asset_id.hpp"

// ── Asset events ───────────────────────────────────────────────────────────
//
// Central header for asset-pipeline EventIDs and their payload structs.
// Include this wherever you Subscribe or Publish asset events.
//
// All five are produced by the AssetWatcher (on its thread, queued) and
// published on the main thread by AssetWatcher::FlushEvents. Assets are
// identified by AssetID only; source paths are display metadata (Phase 13).
//
// EventID allocation — keep in sync with other event headers:
//   1–15  reserved for engine core events
//   16–31 asset pipeline events (this file)
//   32+   game-specific events

// Maximum source path length carried by an event — chosen so the whole
// payload fits EVENT_QUEUE_MAX_PAYLOAD (checked below). Paths are relative to
// the source root, so this is plenty; a longer one is logged and truncated.
constexpr uint32_t ASSET_EVENT_PATH_SIZE = 232;

// A known asset was re-cooked (its source or .meta changed, or Recook All).
// Subscribers: mark the matching registry entry stale.
constexpr auto EVENT_ASSET_UPDATED = EVENT_ID(16);

// A new asset appeared (new source, or the newer copy of a duplicated UUID).
// Subscribers: register it; a registry that already requested this ID before
// it existed should retry (mark stale).
constexpr auto EVENT_ASSET_ADDED = EVENT_ID(17);

// A source disappeared. Its cooked file stays on disk (Decision 9).
constexpr auto EVENT_ASSET_REMOVED = EVENT_ID(18);

// A source + .meta moved or was renamed. No re-cook: the cooked file is named
// by UUID. Only the display path changes.
constexpr auto EVENT_ASSET_MOVED = EVENT_ID(19);

// A cook failed (bad source file, unsupported data, ...). The previous cooked
// file, if any, stays in use. Sent once per failure: the watcher retries only
// after the source or .meta changes (or on Recook All).
constexpr auto EVENT_ASSET_COOK_FAILED = EVENT_ID(20);

struct AssetUpdatedEvent {
    AssetID   id;
    AssetType type = AssetType::Mesh;
};

struct AssetAddedEvent {
    AssetID   id;
    AssetType type = AssetType::Mesh;
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; // relative to the source root, '/' separators
};

struct AssetRemovedEvent {
    AssetID   id;
    AssetType type = AssetType::Mesh;
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; // last known path, relative to the source root
};

struct AssetMovedEvent {
    AssetID   id;
    AssetType type = AssetType::Mesh;
    char      newSourcePath[ASSET_EVENT_PATH_SIZE] = {}; // relative to the source root, '/' separators
};

struct AssetCookFailedEvent {
    AssetID   id;
    AssetType type = AssetType::Mesh;
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; // relative to the source root, '/' separators
};

// Every payload must fit a queue slot — EventQueue refuses anything larger
static_assert(sizeof(AssetUpdatedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetUpdatedEvent too large");
static_assert(sizeof(AssetAddedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetAddedEvent too large");
static_assert(sizeof(AssetRemovedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetRemovedEvent too large");
static_assert(sizeof(AssetMovedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetMovedEvent too large");
static_assert(sizeof(AssetCookFailedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetCookFailedEvent too large");