#pragma once

#include "event_bus.hpp"
#include "event_payload.hpp"
#include "asset_id.hpp"

#include <cstdint>

// ── Asset events ───────────────────────────────────────────────────────────
//
// Central header for asset-pipeline EventIDs and their payload structs.
// Include this wherever you Subscribe or Publish asset events.
//
// All six are produced by the AssetWatcher (on its thread, queued) and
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

// An editor file operation (AssetWatcher::RequestMove / RequestDelete /
// RequestCreateFolder / RequestImport / RequestCreateScene /
// RequestCreateMaterial / RequestWriteMaterial) finished — one event per path, success
// or failure (Phase 18). Asset files ALSO produce the normal ADDED / MOVED /
// REMOVED events on the same poll; folders and scene files produce only this
// one, so the Content Browser listens to it to refresh. The editor toasts the
// failures.
constexpr auto EVENT_ASSET_FILE_OP = EVENT_ID(21);

enum class AssetFileOp : uint8_t {
    Move,         // move or rename: a file, or a folder with everything in it
    Delete,       // to the Recycle Bin
    CreateFolder,
    Import,       // copy in from outside the source tree
    CreateScene,  // a new, empty .noxscene
    CreateMaterial, // a new .noxmat with a caller-chosen UUID (Phase 19)
    WriteMaterial,  // an existing .noxmat rewritten (Phase 19, Step 5)
};

constexpr uint32_t ASSET_FILE_OP_PATH_SIZE   = 128;
constexpr uint32_t ASSET_FILE_OP_REASON_SIZE = 120;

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

struct AssetFileOpEvent {
    AssetFileOp op        = AssetFileOp::Move;
    bool        succeeded = false;
    // Relative to the source root, '/' separators. Success: the resulting path
    // (move target, created folder, imported copy). Failure: the path the
    // request was about (for an import, the external file name).
    char        path[ASSET_FILE_OP_PATH_SIZE]     = {};
    char        reason[ASSET_FILE_OP_REASON_SIZE] = {}; // empty on success
};

// Every payload must fit a queue slot — EventQueue refuses anything larger
static_assert(sizeof(AssetUpdatedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetUpdatedEvent too large");
static_assert(sizeof(AssetAddedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetAddedEvent too large");
static_assert(sizeof(AssetRemovedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetRemovedEvent too large");
static_assert(sizeof(AssetMovedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetMovedEvent too large");
static_assert(sizeof(AssetCookFailedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetCookFailedEvent too large");
static_assert(sizeof(AssetFileOpEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetFileOpEvent too large");