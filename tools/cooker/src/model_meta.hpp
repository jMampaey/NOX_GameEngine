#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Model .meta: settings and sub-assets (roadmap: glTF import, D2 / D7) ───
//
// A model source (.gltf / .glb) is one AssetType::Model container plus the
// assets inside it. Its .meta keeps the container's own uuid and type, its
// import settings, and the sub-assets, each with a key that is stable across
// re-exports:
//
//   {
//     "uuid": "<container>",
//     "type": "model",
//     "scale": 1,
//     "tangents": "auto",
//     "importMaterials": true,
//     "subAssets": [
//       { "key": "mesh:Crate", "uuid": "<mesh>", "type": "mesh" },
//       { "key": "mesh#1",     "uuid": "<mesh>", "type": "mesh" }
//     ],
//     "metaVersion": 1
//   }
//
// Every field after "type" is optional, so metaVersion stays 1: ReadMeta (and
// older engines) ignore them. The settings are always written, so they can be
// seen and edited; changing one makes the .meta newer than the cooked meshes,
// so they are re-cooked.
//
// Writes keep what they aren't about: WriteMeta on a model keeps the settings
// and the list; WriteModelMeta replaces the list and keeps the settings;
// WriteModelMetaWithSettings replaces both. None of them overwrites a file
// whose settings can't be read (a hand-edit typo must be fixed, not lost).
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

// Where a model's tangents come from (D7)
enum class ModelTangents : uint8_t {
    Auto,     // "auto": the file's, when every primitive of the mesh has them; else MikkTSpace
    Generate, // "generate": always MikkTSpace, ignoring the file's
};

struct ModelImportSettings {
    float         scale           = 1.f;  // "scale": uniform, after the node transform; finite and > 0
    ModelTangents tangents        = ModelTangents::Auto;
    bool          importMaterials = true; // "importMaterials": generate .noxmat files (step 5)

    bool operator==(const ModelImportSettings& other) const {
        return scale == other.scale && tangents == other.tangents && importMaterials == other.importMaterials;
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

// Reads a model .meta's import settings; missing fields are the defaults.
// False (with `error`) for an unreadable file, or a setting of the wrong JSON
// type or out of range ("scale" not a positive finite number, "tangents" not
// "auto" or "generate"). A missing file gives the defaults and true.
bool ReadModelImportSettings(const char* metaPath, ModelImportSettings* out, std::string* error = nullptr);

// Writes a model .meta (atomically, deterministic bytes): `meta`'s uuid and
// type (which must be AssetType::Model), the file's current import settings
// (the defaults when it has none), and exactly `subAssets`, in order.
// Refuses an entry with an empty key, an invalid UUID or a Model type, and a
// file whose settings can't be read.
bool WriteModelMeta(const char* metaPath, const AssetMeta& meta, const std::vector<SubAssetEntry>& subAssets);

// Same, with new import settings (the editor's import settings panel, tests).
// Refuses settings out of range. Keeps the file's sub-asset list (none
// written when it has none).
bool WriteModelMetaWithSettings(const char* metaPath, const AssetMeta& meta, const ModelImportSettings& settings);

// What WriteMeta does for a model: writes `meta`'s uuid and type and keeps
// the settings and list already in the file. Without a readable list it
// writes no "subAssets" field at all — never an empty one, which would mean
// "imported, and empty" and stop the scanner from importing the file.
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