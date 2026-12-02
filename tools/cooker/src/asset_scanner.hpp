#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── AssetScanner ───────────────────────────────────────────────────────────
//
// The single implementation of "what changed in the source tree since last
// time" (Phase 13, Step 3). AssetDatabase::Scan runs it once at startup and
// the AssetWatcher runs it on every poll, so both always agree on what counts
// as a move, a duplicate or a removal.
//
// Scan() compares the file system against the table from the previous scan
// and returns a list of changes. It writes .meta files where the rules say so
// (a missing meta, the newer copy of a duplicated UUID, a model's sub-asset
// list) but it never cooks and never publishes events — the caller decides
// what to do with the changes (Cook() is provided for that). No threads, no
// sleeping: tests call Scan() directly and deterministically.
//
// Warnings are returned, never logged: a lasting problem such as an orphaned
// .meta is found again on every scan, and logging it each time would flood the
// Console twice a second. The database logs its startup warnings once; the
// watcher logs only warnings that weren't there on the previous poll.
//
// Rules, applied in this order within one scan:
//   1. Every supported source (.obj .png .jpg .jpeg .tga .noxmat .gltf .glb)
//      under the root is matched with "<source>.meta".
//        - no meta          → generate a UUID and write the meta
//        - broken meta      → warning; the asset is skipped, and an entry the
//                             table already had for that path is KEPT (never
//                             reported as removed, never re-UUIDed)
//        - meta from a newer engine version → same as broken, never rewritten
//        - a source moved WITHOUT its meta: if, in this scan, exactly one
//          .meta became orphaned (the table knew its source until now) for a
//          source with the same file name and type, and exactly one meta-less
//          source has that name, the .meta is moved next to the source and the
//          asset keeps its UUID (a Moved change, reported as a warning).
//          Anything ambiguous gets a new UUID instead.
//   2. Duplicate UUIDs (a source copied together with its meta): the copy
//      with the OLDEST creation time keeps the UUID, every other copy gets a
//      new UUID written to its meta (Decision 8). Creation time, because
//      Windows keeps the last-write time on copy but sets a new creation time.
//      A model copy also gets new UUIDs for all of its sub-assets.
//   2b. Models (glTF import, step 2): the file is re-read (ParseGltfFile) when
//      its meta has no "subAssets" list yet or the file is newer than its
//      meta, and the list is synced: known keys keep their UUIDs, new keys
//      get new ones, vanished keys are dropped (ImportModel). Its embedded
//      textures and its materials are sub-assets too, cooked from the file
//      (D9); nothing is written next to it but .meta files (for textures it
//      references by URI). The meta is
//      rewritten after every re-read — identical bytes when nothing changed,
//      so no Git diff, but newer than the file, so the next poll doesn't
//      read it again. A file that can't be parsed keeps the list it had
//      (warning); a broken list is treated like a broken meta.
//      The table holds the model itself (AssetType::Model, the file's path)
//      and one record per sub-asset, whose path is "<file>|<key>"
//      (MakeSubAssetPath, model_meta.hpp).
//   3. Each remaining (UUID, path) is compared with the table:
//        - UUID unknown                  → Added
//        - UUID known at another path    → Moved (moves never need a re-cook:
//                                          the cooked file name is the UUID)
//        - UUID known at the same path   → Modified, only if it needs a cook
//      Moving a model moves its sub-assets too: each gets its own Moved.
//   4. Table entries whose UUID was not seen anywhere → Removed. Because moves
//      are matched by UUID first, a move is never reported as remove + add.
//   5. A .meta whose source file doesn't exist is reported as an orphan
//      warning and left on disk — the user may be halfway through a move.
//
// A cook is needed when the cooked file "<cookedDir>/<uuid>.<ext>" is
// missing, older than the source or its .meta, or written in an older format
// version. needsCook is set on Added / Moved / Modified changes accordingly.
// A model has no cooked file; each of its sub-assets is checked like any
// asset, against the model file and the model's .meta, and Cook() cooks just
// that mesh from the model (CookModelMesh, model_cook.hpp).
//
// Paths in the table and in changes are relative to the source root, with
// forward slashes ("props/crate.obj").
//
// Thread safety: an AssetScanner instance and its table must only be used
// from one thread at a time. The startup scan and the watcher each own theirs.

struct AssetRecord {
    AssetID     id;
    AssetType   type = AssetType::Mesh;
    std::string sourcePath; // relative to the source root, '/' separators; "<file>|<key>" for a sub-asset
    std::string label;      // a sub-asset's display label from its model's .meta (glTF import, E6); usually empty
};

using AssetTable = std::vector<AssetRecord>;

enum class AssetChangeKind : uint8_t {
    Added,
    Moved,
    Modified,
    Removed,
};

struct AssetChange {
    AssetChangeKind kind      = AssetChangeKind::Added;
    AssetID         id;
    AssetType       type      = AssetType::Mesh;
    std::string     sourcePath;   // current path (for Removed: the last known path)
    std::string     previousPath; // Moved only
    bool            needsCook = false;
};

struct AssetScanResult {
    std::vector<AssetChange> changes;
    std::vector<std::string> warnings; // orphaned / broken metas, regenerated duplicates, unreadable files
};

class AssetScanner {
public:
    AssetScanner(std::string sourceRoot, std::string cookedDir);

    // Compare the file system with `table`, update `table` to match, and return
    // what changed. A missing source root is reported as a warning and treated
    // as "nothing seen", so every known asset is reported Removed.
    AssetScanResult Scan(AssetTable& table) const;

    // Cook the source of an Added / Moved / Modified change to its UUID-named
    // cooked file (a sub-asset: that mesh, from its model). Returns false
    // (logged) on failure; true without doing anything for a model itself.
    bool Cook(const AssetChange& change) const;

    // "<cookedDir>/<uuid>.noxmesh|.noxtex|.noxmtl"; empty for a model
    [[nodiscard]] std::string CookedPath(AssetID id, AssetType type) const;

    // Absolute-ish path of a table/change path: "<sourceRoot>/<relative>"
    [[nodiscard]] std::string SourcePath(const std::string& relative) const;

    [[nodiscard]] const std::string& SourceRoot() const { return m_sourceRoot; }
    [[nodiscard]] const std::string& CookedDir() const { return m_cookedDir; }

private:
    [[nodiscard]] bool NeedsCook(const std::string& relativeSource, AssetID id, AssetType type) const;

    std::string m_sourceRoot;
    std::string m_cookedDir;
};

// ── Orphaned files (Decision 9) ────────────────────────────────────────────
// Leftovers that nothing refers to any more. Never deleted automatically —
// the Assets panel lists them and deletes only after confirmation (through
// AssetWatcher::RequestCleanOrphans, so the watcher stays the only writer).
//   cookedFiles — files in the cooked folder with a cooked extension whose
//                 name is not "<uuid>.<ext>" of an asset in the table (this
//                 includes old path-named files like "cube.noxmesh", and the
//                 cooked meshes of sub-assets a re-export dropped)
//   metaFiles   — "<x>.meta" under the source root whose source "<x>" is missing
// Paths are full paths (root + relative, '/' separators), sorted.
struct OrphanedFiles {
    std::vector<std::string> cookedFiles;
    std::vector<std::string> metaFiles;

    [[nodiscard]] bool   Empty() const { return cookedFiles.empty() && metaFiles.empty(); }
    [[nodiscard]] size_t Count() const { return cookedFiles.size() + metaFiles.size(); }
};

OrphanedFiles FindOrphanedFiles(const AssetScanner& scanner, const AssetTable& table);

// A path the editor may create under the source root: relative, '/' or '\'
// separators, no "." / ".." components, no drive letter, none of < > : " | ? *
// and no control characters. An empty string is not safe.
bool IsSafeRelativePath(const std::string& path);

// Finds an entry by UUID, or nullptr
AssetRecord* FindRecord(AssetTable& table, AssetID id);
const AssetRecord* FindRecord(const AssetTable& table, AssetID id);