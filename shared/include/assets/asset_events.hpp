#pragma once

#include "event_bus.hpp"
#include "event_payload.hpp"
#include "asset_id.hpp"

#include <cstdint>

/// @file
/// Asset-pipeline event IDs and their payload structs.
///
/// Include this wherever you subscribe to or publish asset events. All of
/// them are produced by the AssetWatcher on its own thread, queued, and
/// published on the main thread by AssetWatcher::FlushEvents. Assets are
/// identified by AssetID only; source paths are display metadata.
///
/// **EventID allocation** (keep in sync with other event headers):
/// | Range  | Use                         |
/// |--------|-----------------------------|
/// | 1-15   | Reserved for engine core    |
/// | 16-31  | Asset pipeline (this file)  |
/// | 32+    | Game-specific events        |

/// Maximum source path length carried by an asset event, including the NUL.
///
/// Chosen so the whole payload fits EVENT_QUEUE_MAX_PAYLOAD (checked by
/// static_asserts at the end of this file). Paths are relative to the source
/// root, so this is plenty; a longer one is logged and truncated.
constexpr uint32_t ASSET_EVENT_PATH_SIZE = 232;

/// A known asset was re-cooked: its source or .meta changed, or Recook All ran.
///
/// Payload: AssetUpdatedEvent. Subscribers mark the matching registry entry stale.
constexpr auto EVENT_ASSET_UPDATED = EVENT_ID(16);

/// A new asset appeared: a new source, or the newer copy of a duplicated UUID.
///
/// Payload: AssetAddedEvent. Subscribers register it; a registry that already
/// requested this ID before it existed should retry (mark stale).
constexpr auto EVENT_ASSET_ADDED = EVENT_ID(17);

/// A source disappeared. Its cooked file stays on disk.
///
/// Payload: AssetRemovedEvent.
constexpr auto EVENT_ASSET_REMOVED = EVENT_ID(18);

/// A source and its .meta moved or were renamed.
///
/// No re-cook happens, because the cooked file is named by UUID; only the
/// display path changes. Payload: AssetMovedEvent.
constexpr auto EVENT_ASSET_MOVED = EVENT_ID(19);

/// A cook failed (bad source file, unsupported data, ...).
///
/// The previous cooked file, if any, stays in use. Sent once per failure: the
/// watcher retries only after the source or .meta changes, or on Recook All.
/// Payload: AssetCookFailedEvent.
constexpr auto EVENT_ASSET_COOK_FAILED = EVENT_ID(20);

/// An editor file operation finished, one event per path, success or failure.
///
/// Sent for AssetWatcher::RequestMove, RequestDelete, RequestCreateFolder,
/// RequestImport, RequestCreateScene, RequestCreateMaterial,
/// RequestWriteMaterial, RequestExtractMaterials, RequestUseEmbeddedMaterial,
/// RequestModelSettings and RequestTextureSettings.
/// Asset files also produce the normal ADDED / MOVED / REMOVED events on the
/// same poll; folders and scene files produce only this one, so the Content
/// Browser listens to it to refresh. The editor shows failures as
/// notifications. Payload: AssetFileOpEvent.
constexpr auto EVENT_ASSET_FILE_OP = EVENT_ID(21);

/// Kind of editor file operation in an AssetFileOpEvent.
enum class AssetFileOp : uint8_t {
    Move,           ///< Move or rename: a file, or a folder with everything in it.
    Delete,         ///< Move to the Recycle Bin.
    CreateFolder,   ///< Create a folder.
    Import,         ///< Copy in from outside the source tree.
    CreateScene,    ///< Create a new, empty .noxscene.
    CreateMaterial, ///< Create a new .noxmat with a caller-chosen UUID.
    WriteMaterial,  ///< Rewrite an existing .noxmat.
    /// Write a model's embedded materials as .noxmat files and remap its
    /// meshes to them (glTF import, E4). One event per written file; a
    /// failure names the model.
    ExtractMaterials,
    /// Remove a remap entry: the model's meshes use its embedded material
    /// again. The path is the model's.
    UseEmbeddedMaterial,
    /// Change import settings: a model's (scale, tangents, importMaterials)
    /// or a texture's (usage, flipGreen; a .png or a model's embedded one).
    /// The path is the file's, or the sub-asset's "<model>|<key>".
    ImportSettings,
};

/// Size of AssetFileOpEvent::path, including the NUL.
constexpr uint32_t ASSET_FILE_OP_PATH_SIZE   = 128;
/// Size of AssetFileOpEvent::reason, including the NUL.
constexpr uint32_t ASSET_FILE_OP_REASON_SIZE = 120;

/// Payload of EVENT_ASSET_UPDATED.
struct AssetUpdatedEvent {
    AssetID   id;                      ///< The re-cooked asset.
    AssetType type = AssetType::Mesh;  ///< Its type.
};

/// Payload of EVENT_ASSET_ADDED.
struct AssetAddedEvent {
    AssetID   id;                      ///< The new asset.
    AssetType type = AssetType::Mesh;  ///< Its type.
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; ///< Relative to the source root, '/' separators.
};

/// Payload of EVENT_ASSET_REMOVED.
struct AssetRemovedEvent {
    AssetID   id;                      ///< The removed asset.
    AssetType type = AssetType::Mesh;  ///< Its type.
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; ///< Last known path, relative to the source root.
};

/// Payload of EVENT_ASSET_MOVED.
struct AssetMovedEvent {
    AssetID   id;                      ///< The moved asset.
    AssetType type = AssetType::Mesh;  ///< Its type.
    char      newSourcePath[ASSET_EVENT_PATH_SIZE] = {}; ///< Relative to the source root, '/' separators.
};

/// Payload of EVENT_ASSET_COOK_FAILED.
struct AssetCookFailedEvent {
    AssetID   id;                      ///< The asset that failed to cook.
    AssetType type = AssetType::Mesh;  ///< Its type.
    char      sourcePath[ASSET_EVENT_PATH_SIZE] = {}; ///< Relative to the source root, '/' separators.
};

/// Payload of EVENT_ASSET_FILE_OP.
struct AssetFileOpEvent {
    AssetFileOp op        = AssetFileOp::Move; ///< Which operation finished.
    bool        succeeded = false;             ///< True if it succeeded.
    /// Relative to the source root, '/' separators. On success: the resulting
    /// path (move target, created folder, imported copy). On failure: the path
    /// the request was about (for an import, the external file name).
    char        path[ASSET_FILE_OP_PATH_SIZE]     = {};
    char        reason[ASSET_FILE_OP_REASON_SIZE] = {}; ///< Why it failed; empty on success.
};

// Every payload must fit a queue slot — EventQueue refuses anything larger
static_assert(sizeof(AssetUpdatedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetUpdatedEvent too large");
static_assert(sizeof(AssetAddedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetAddedEvent too large");
static_assert(sizeof(AssetRemovedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetRemovedEvent too large");
static_assert(sizeof(AssetMovedEvent)   <= EVENT_QUEUE_MAX_PAYLOAD, "AssetMovedEvent too large");
static_assert(sizeof(AssetCookFailedEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetCookFailedEvent too large");
static_assert(sizeof(AssetFileOpEvent) <= EVENT_QUEUE_MAX_PAYLOAD, "AssetFileOpEvent too large");