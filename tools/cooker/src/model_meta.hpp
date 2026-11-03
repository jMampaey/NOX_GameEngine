#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <string>
#include <vector>

// ── Model .meta: sub-assets (roadmap: glTF import, step 2, D2) ─────────────
//
// A model source (.gltf / .glb) is one AssetType::Model container plus the
// assets inside it. Its .meta keeps the container's own uuid and type, and
// lists the sub-assets, each with a key that is stable across re-exports:
//
//   {
//     "uuid": "<container>",
//     "type": "model",
//     "subAssets": [
//       { "key": "mesh:Crate", "uuid": "<mesh>", "type": "mesh" },
//       { "key": "mesh#1",     "uuid": "<mesh>", "type": "mesh" }
//     ],
//     "metaVersion": 1
//   }
//
// "subAssets" is an optional field, so metaVersion stays 1: ReadMeta (and
// older engines) ignore it, and ReadSubAssets reads it. WriteMeta on a model
// keeps the list that is already in the file, so code that only changes the
// container (a renewed duplicate UUID, say) can't drop the meshes' identities
// by accident. WriteModelMeta replaces the list.
//
// Cooker-internal (std::vector / std::string), never in a shared header.

struct SubAssetEntry {
    std::string key;                  // "mesh:<name>" or "mesh#<index>" (ImportedMesh::key)
    AssetID     id;
    AssetType   type = AssetType::Mesh;

    bool operator==(const SubAssetEntry& other) const {
        return key == other.key && id == other.id && type == other.type;
    }
};

enum class SubAssetReadResult : uint8_t {
    Ok,        // the list was read (it may be empty)
    Absent,    // no "subAssets" field yet: the model was never imported
    NotFound,  // no .meta file
    Malformed, // not JSON, or a bad entry: not an array of { key, uuid, type },
               // an empty key, an invalid UUID, an unknown or non-sub-asset
               // type, or a key or UUID that appears twice
};

// Reads the "subAssets" list of a model .meta. `out` is written only on Ok.
SubAssetReadResult ReadSubAssets(const char* metaPath, std::vector<SubAssetEntry>* out, std::string* error = nullptr);

// Writes a model .meta (atomically, deterministic bytes): `meta`'s uuid and
// type (which must be AssetType::Model) and exactly `subAssets`, in order.
// Refuses an entry with an empty key, an invalid UUID or a Model type.
bool WriteModelMeta(const char* metaPath, const AssetMeta& meta, const std::vector<SubAssetEntry>& subAssets);

// What WriteMeta does for a model: writes `meta`'s uuid and type and keeps the
// list already in the file. Without a readable list it writes no
// "subAssets" field at all — never an empty one, which would mean "imported,
// and empty" and stop the scanner from importing the file.
bool WriteModelMetaKeepingSubAssets(const char* metaPath, const AssetMeta& meta);

// The sub-asset list after an import: one entry per key, in `keys` order.
// A key that `existing` already has keeps its UUID (and so every scene and
// material reference to it); a new key gets a new UUID; keys that are no
// longer in the file are dropped.
std::vector<SubAssetEntry> SyncSubAssets(const std::vector<SubAssetEntry>& existing,
                                         const std::vector<std::string>& keys, AssetType type);

// ── Sub-asset paths ────────────────────────────────────────────────────────
// A sub-asset's AssetRecord::sourcePath is its model's path, '|', and its
// key: "props/crate.glb|mesh:Crate". '|' can't appear in a source path
// (Windows refuses it; IsSafeRelativePath too), so the split is unambiguous
// and a sub-asset path never names a real file.

constexpr char kSubAssetSeparator = '|';

std::string MakeSubAssetPath(const std::string& sourcePath, const std::string& key);

// True for a sub-asset path. `source` / `key` (optional) receive the parts.
bool SplitSubAssetPath(const std::string& path, std::string* source, std::string* key);

// The file a record's path belongs to: the model for a sub-asset, the path
// itself otherwise.
std::string SourceFileOf(const std::string& path);