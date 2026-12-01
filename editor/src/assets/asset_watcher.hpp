#pragma once

#include "asset_events.hpp"
#include "asset_scanner.hpp"
#include "cooker.hpp" // MaterialSource
#include "event_bus.hpp"
#include "event_payload.hpp"
#include "model_meta.hpp" // ModelImportSettings, ClipSettings

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ── AssetWatcher ───────────────────────────────────────────────────────────
//
// Polls the source tree on a background thread, cooks what changed, and
// queues asset events (asset_events.hpp) for delivery on the main thread.
// The change detection itself is AssetScanner — the same code the startup
// AssetDatabase::Scan uses, so both always agree on moves, duplicates and
// removals.
//
// Per poll, each AssetScanner change becomes:
//   Added    → cook (if needed), then EVENT_ASSET_ADDED
//   Moved    → EVENT_ASSET_MOVED (no cook — the cooked file is named by UUID)
//   Modified → cook, then EVENT_ASSET_UPDATED (only if the cook succeeded)
//   Removed  → EVENT_ASSET_REMOVED (the cooked file stays on disk)
// A cook that fails is not retried every poll: it waits until the source or
// its .meta changes again (or Recook All), so a broken file logs one error,
// not two per second. Scanner warnings (orphaned or broken .meta files,
// duplicates) are likewise logged once, when they first appear.
//
// Ownership (Phase 13, Decision 7): Init receives the table from
// AssetDatabase::Snapshot and owns its copy from then on. The watcher thread
// is the only writer of .meta files after startup.
//
// Threading — queue-and-drain: the watcher thread never calls
// EventBus::Publish (EventBus is not thread-safe). Events go into an
// UNBOUNDED queue — the number of events per poll grows with the number of
// assets, so a fixed ring would silently drop some (e.g. Recook All on a big
// project). The main thread calls FlushEvents(bus) once per frame.
//
// Usage:
//   AssetWatcher watcher;
//   watcher.Init("game/assets", "assets", database.Snapshot());
//   // top of each frame:
//   watcher.FlushEvents(&eventBus);
//   // ... editor runs ...
//   watcher.Shutdown();

class AssetWatcher {
public:
    AssetWatcher() = default;
    ~AssetWatcher() { Shutdown(); }

    // Non-copyable
    AssetWatcher(const AssetWatcher&)            = delete;
    AssetWatcher& operator=(const AssetWatcher&) = delete;

    // Runs one ScanOnce() synchronously — so everything stale is cooked before
    // the game loads its assets — then starts polling every pollMs on a
    // background thread. startThread = false skips the thread (tests drive
    // ScanOnce() themselves). Returns false for a null path or a thread that
    // failed to start.
    // knownWarnings: warnings the caller already reported (the startup
    // AssetDatabase::Scan) — not logged again by the first poll.
    bool Init(const char* sourceRoot, const char* cookedDir, const AssetTable& snapshot,
              uint32_t pollMs = 500, bool startThread = true,
              const std::vector<std::string>& knownWarnings = {});

    // Stop the watcher thread and join it. Safe to call multiple times.
    void Shutdown();

    // Re-cook every known asset on the next poll. Safe from any thread.
    void RecookAll() { m_recookAll = true; }

    // One poll: scan, cook, queue events. Called by the watcher thread; call
    // it directly only when Init was given startThread = false.
    void ScanOnce();

    // Publish every queued event onto bus, in order. Main thread only, once
    // per frame. A null bus is an error (logged once) and discards the events.
    void FlushEvents(EventBus* bus);

    [[nodiscard]] const std::string& CookedDir() const { return m_cookedDir; }
    [[nodiscard]] const std::string& SourceRoot() const { return m_sourceRoot; }

    // Warnings of the most recent poll (orphaned / broken .meta files, ...).
    // Safe from any thread — the Assets panel shows them.
    [[nodiscard]] std::vector<std::string> CurrentWarnings() const;

    // ── File operations for the editor (Decision 7, Phase 18 Decision 2) ───
    // Queued from any thread and carried out by the watcher, in the order they
    // were requested, at the start of its next poll — so every change to the
    // source tree goes through the one thread that owns the table. The poll
    // then sees the result normally (a moved asset becomes a MOVED event, a
    // deleted one REMOVED, an imported one ADDED).
    //
    // Every Move / Delete / CreateFolder / Import / CreateScene request produces one
    // EVENT_ASSET_FILE_OP per path, success or failure — the only event for
    // folders and scene files, which aren't assets. Failures are logged too.
    //
    // All paths except RequestImport's external files are relative to the
    // source root ('/' or backslash separators) and must pass IsSafeRelativePath.
    // "Managed files" are asset sources (.obj, .png) and scenes (.noxscene);
    // a source's .meta always travels with it and is never addressed itself.

    // Move / rename a managed file (with its .meta), or a folder with
    // everything in it — every .meta moves along, so every UUID survives.
    // Refused if a path is unsafe, the source is missing, the target exists
    // (a case-only rename is allowed), a file's extension would change, or a
    // folder would move into itself.
    void RequestMove(std::string fromRelative, std::string toRelative);

    // Send managed files (with their .meta) or folders (recursively) to the
    // Recycle Bin. Refused per path if it is unsafe, missing, or a file that
    // isn't managed (an unknown file inside a deleted folder does go along).
    void RequestDelete(std::vector<std::string> relativePaths);

    // Create a folder (and any missing parents). Refused if the path is
    // unsafe or anything already exists there.
    void RequestCreateFolder(std::string relativePath);

    // Copy external .obj / .png files into targetFolder ("" = the source
    // root). A name clash gets a suffix: "crate (1).obj". An external .meta is
    // NOT copied — each import is a new asset with a new UUID. Other file
    // types, missing files and an unsafe target folder are refused.
    void RequestImport(std::vector<std::string> externalPaths, std::string targetFolder);

    // Write a new, empty scene file (no entities, no materials) at the
    // relative path. Refused if the path is unsafe, doesn't end in
    // .noxscene, or anything already exists there. Scenes aren't assets, but
    // the source tree has one writer, so the Content Browser's New Scene comes
    // through here too.
    void RequestCreateScene(std::string relativePath);

    // ── Materials (Phase 19) ────────────────────────────────────────────────
    // Write a new .noxmat with its .meta, using the UUID the caller chose —
    // so the caller can store references to it right away instead of waiting
    // a scan for the watcher to assign one (the v2 → v3 migration depends on
    // this). The .meta is written first, so the next scan adopts that UUID.
    // Refused if the path is unsafe, doesn't end in .noxmat, the source or
    // its .meta already exists, or the UUID is invalid or already an asset.
    void RequestCreateMaterial(std::string relativePath, MaterialSource material, AssetID id);

    // Rewrite an existing .noxmat (atomically). The next scan sees the change
    // and re-cooks it. Refused if the path is unsafe, isn't a .noxmat, or
    // the file doesn't exist.
    void RequestWriteMaterial(std::string relativePath, MaterialSource material);

    // ── Model materials (glTF import, E4) ──────────────────────────────────
    // Extract Materials: write the model's embedded materials (the keys
    // given; empty = every one not extracted yet) as .noxmat files into
    // folderRelative ("" = the source root) and remap its meshes to them
    // (ExtractModelMaterials, model_import.hpp). One EVENT_ASSET_FILE_OP
    // (ExtractMaterials) per written file; a failure names the model. The
    // next scan finds the new materials and re-cooks the model's meshes.
    void RequestExtractMaterials(std::string modelRelative, std::string folderRelative,
                                 std::vector<std::string> keys = {});

    // Use embedded: drop `key` from the model's remap, so its meshes use the
    // embedded material again (the extracted file stays). One
    // EVENT_ASSET_FILE_OP (UseEmbeddedMaterial) with the model's path.
    void RequestUseEmbeddedMaterial(std::string modelRelative, std::string key);

    // ── Import settings (glTF import, E5) ──────────────────────────────────
    // A model's settings, written to its .meta (keeping everything else).
    // Scale and tangents re-cook its sub-assets; a change of importMaterials
    // also has it re-imported (its sub-asset list changes). One
    // EVENT_ASSET_FILE_OP (ImportSettings) with the model's path.
    void RequestModelSettings(std::string modelRelative, ModelImportSettings settings);

    // The same, and the notifies of the clips in `clips` (Skeletal animation,
    // step 5): each entry replaces that key's notifies; an entry without
    // notifies removes them. Clips not listed keep theirs. Refused (nothing
    // written) if a notify isn't valid (IsValidClipNotify) or a key is empty.
    void RequestModelSettings(std::string modelRelative, ModelImportSettings settings,
                              std::vector<ClipSettings> clips);

    // A texture's usage and flipGreen: a texture file's .meta, or — for
    // "<model>|<key>" — the embedded texture's entry in its model's .meta.
    // The texture (or the model's sub-assets) is re-cooked. One
    // EVENT_ASSET_FILE_OP (ImportSettings) with the given path.
    void RequestTextureSettings(std::string textureRelative, TextureUsage usage, bool flipGreen);

    // An environment's (.hdr) import settings, in its .meta. Refused (nothing
    // written) if a setting is out of range (IsValidEnvironmentSettings). The
    // environment is re-cooked, unless nothing changed. One
    // EVENT_ASSET_FILE_OP (ImportSettings) with the given path.
    void RequestEnvironmentSettings(std::string environmentRelative, EnvironmentImportSettings settings);

    // Delete the given files — but only those that are STILL orphaned when
    // the request runs (FindOrphanedFiles against the watcher's own table),
    // so a file that was adopted or re-used in the meantime is kept.
    void RequestCleanOrphans(std::vector<std::string> paths);

    // How RequestDelete deletes: MoveToRecycleBin unless replaced. Tests pass
    // a permanent delete so they don't fill the Recycle Bin. Call before Init
    // (the watcher thread reads it). Fills *error on failure.
    using DeleteFunction = bool (*)(const std::vector<std::filesystem::path>& paths, std::string* error);
    void SetDeleteFunction(DeleteFunction function);

private:
    template<typename Payload>
    void Enqueue(EventID id, const Payload& payload);

    // Cooks unless the same source + meta already failed to cook (force skips
    // that check). Returns true only for a successful cook.
    bool TryCook(const AssetChange& change, bool force);

    void ThreadMain();

    // Logs the warnings of this poll that weren't there on the previous one.
    // A problem that persists is logged once; if it clears and comes back,
    // it is logged again.
    void ReportWarnings(std::vector<std::string> warnings);

    // Carries out the queued file requests and orphan cleanups (watcher thread)
    void ProcessRequests();
    void ProcessCleanOrphans(const std::vector<std::string>& paths);

    // One file operation each; false + *reason on refusal or failure
    bool MoveEntry(const std::string& fromRelative, const std::string& toRelative, std::string* reason);
    bool DeleteEntry(const std::string& relative, std::string* reason);
    bool CreateFolder(const std::string& relative, std::string* reason);
    bool CreateScene(const std::string& relative, std::string* reason);
    bool CreateMaterial(const std::string& relative, const MaterialSource& material, const AssetID& id,
                        std::string* reason);
    bool WriteMaterial(const std::string& relative, const MaterialSource& material, std::string* reason);
    bool ImportFile(const std::string& external, const std::string& targetFolder,
                    std::string* importedRelative, std::string* reason);

    // Logs the outcome and queues its EVENT_ASSET_FILE_OP
    void ReportFileOp(AssetFileOp op, bool succeeded, const std::string& path, const std::string& reason);

    // uint64_t storage: 8-byte aligned without alignas (which MSVC flags
    // with C4324 under /W4 /WX) — subscribers read AssetIDs straight from it
    struct PendingEvent {
        EventID  id = 0;
        uint64_t payload[EVENT_QUEUE_MAX_PAYLOAD / sizeof(uint64_t)] = {};
    };

    struct FailedCook {
        AssetID                         id;
        std::filesystem::file_time_type stamp; // newest of source and .meta at the failed cook
    };

    // ── Poll state — watcher thread only (or the test calling ScanOnce) ────
    std::unique_ptr<AssetScanner> m_scanner;
    AssetTable                    m_table;
    std::vector<FailedCook>       m_failedCooks;
    std::vector<std::string>      m_lastWarnings; // written under m_warningsLock
    std::string                   m_sourceRoot;
    std::string                   m_cookedDir;
    uint32_t                      m_pollMs = 500;

    // ── Cross-thread ───────────────────────────────────────────────────────
    std::mutex                m_eventsLock;
    std::vector<PendingEvent> m_events;

    mutable std::mutex m_warningsLock;

    // Move: paths = {from}, target = to. Delete: paths. CreateFolder: target.
    // Import: paths = external files, target = folder. CreateScene: target.
    // CreateMaterial: target, material, id. WriteMaterial: target, material.
    // ExtractMaterials: target = model, folder, paths = keys.
    // UseEmbeddedMaterial: target = model, paths = {key}.
    // ImportSettings: target = the file or sub-asset path, and the settings.
    struct FileRequest {
        FileRequest(const AssetFileOp op_, std::vector<std::string> paths_, std::string target_)
            : op(op_), paths(std::move(paths_)), target(std::move(target_)) {}

        AssetFileOp              op = AssetFileOp::Move;
        std::vector<std::string> paths;
        std::string              target;
        MaterialSource           material; // CreateMaterial / WriteMaterial
        AssetID                  id;       // CreateMaterial
        std::string              folder;   // ExtractMaterials
        // ImportSettings: a model's (modelSettings, clips) or a texture's (usage, flipGreen)
        bool                      forModel  = false;
        ModelImportSettings       modelSettings;
        std::vector<ClipSettings> clips; // notifies to replace, by clip key (may be empty)
        TextureUsage              usage     = TextureUsage::Color;
        bool                      flipGreen = false;
        // ImportSettings for an environment
        bool                      forEnvironment = false;
        EnvironmentImportSettings environment;
    };
    // ImportSettings requests (model or texture); false + *reason on failure
    bool WriteImportSettings(const FileRequest& request, std::string* reason);

    std::mutex               m_requestsLock;
    std::vector<FileRequest> m_fileRequests;
    std::vector<std::string> m_cleanRequests;

    DeleteFunction m_delete = nullptr; // nullptr = MoveToRecycleBin

    std::thread             m_thread;
    std::mutex              m_stopLock;
    std::condition_variable m_stopSignal;
    bool                    m_stop = false;

    std::atomic<bool> m_recookAll{false};
    bool              m_warnedNullBus = false; // main thread only
};