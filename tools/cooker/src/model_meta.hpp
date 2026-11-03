#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Model .meta: settings, sub-assets, materials (glTF import, D2 / D7) ────
//
// A model source (.gltf / .glb) is one AssetType::Model container plus the
// assets inside it. Its .meta keeps the container's own uuid and type, its
// import settings, the sub-assets (each with a key that is stable across
// re-exports), and which .noxmat file each of the model's materials was
// imported as:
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
//     "materials": [
//       { "key": "material:Wood", "uuid": "<a .noxmat asset>" }
//     ],
//     "metaVersion": 1
//   }
//
// Every field after "type" is optional, so metaVersion stays 1: ReadMeta (and
// older engines) ignore them. The settings are always written, so they can be
// seen and edited; changing one makes the .meta newer than the cooked meshes,
// so they are re-cooked.
//
// "materials" are references, not sub-assets: each .noxmat is a normal
// material asset with its own file and .meta, which the user edits (D2). The
// list only remembers which file a glTF material became, so a re-import
// neither creates a second one nor overwrites the user's edits.
//
// Writes keep what they aren't about: every helper below reads the whole
// file, changes its part and writes everything back. None of them overwrites
// a file that can't be read (a hand-edit typo must be fixed, not lost).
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

// One glTF material and the .noxmat it was imported as
struct MaterialRef {
    std::string key; // "material:<name>" or "material#<index>" (ModelMaterialKeys)
    AssetID     id;  // the .noxmat's AssetID

    bool operator==(const MaterialRef& other) const { return key == other.key && id == other.id; }
};

// Where a model's tangents come from (D7)
enum class ModelTangents : uint8_t {
    Auto,     // "auto": the file's, when every primitive of the mesh has them; else MikkTSpace
    Generate, // "generate": always MikkTSpace, ignoring the file's
};

struct ModelImportSettings {
    float         scale           = 1.f;  // "scale": uniform, after the node transform; finite and > 0
    ModelTangents tangents        = ModelTangents::Auto;
    bool          importMaterials = true; // "importMaterials": generate .noxmat files and use them

    bool operator==(const ModelImportSettings& other) const {
        return scale == other.scale && tangents == other.tangents && importMaterials == other.importMaterials;
    }
};

// The whole model .meta
struct ModelMetaData {
    AssetMeta                  container;            // uuid and type (AssetType::Model)
    ModelImportSettings        settings;
    bool                       hasSubAssets = false; // false: never imported ("subAssets" absent)
    std::vector<SubAssetEntry> subAssets;
    std::vector<MaterialRef>   materials;
};

enum class SubAssetReadResult : uint8_t {
    Ok,        // the list was read (it may be empty)
    Absent,    // no "subAssets" field yet: the model was never imported
    NotFound,  // no .meta file
    Malformed, // not JSON, a bad setting, or a bad entry: not an array of
               // { key, uuid[, type] }, an empty key, an invalid UUID, an
               // unknown or non-sub-asset type, or a key or UUID that
               // appears twice in a list
};

// Reads a whole model .meta. `out` is written on Ok and Absent (then
// hasSubAssets is false). The container's uuid and type are read too, but
// only checked by ReadMeta, which every caller has run first.
SubAssetReadResult ReadModelMeta(const char* metaPath, ModelMetaData* out, std::string* error = nullptr);

// Writes a whole model .meta (atomically, deterministic bytes). Refuses a
// container that isn't a valid Model, settings out of range, and list
// entries with an empty key or an invalid UUID (or a Model sub-asset).
bool WriteModelMeta(const char* metaPath, const ModelMetaData& data);

// Reads the "subAssets" list of a model .meta. `out` is written only on Ok.
SubAssetReadResult ReadSubAssets(const char* metaPath, std::vector<SubAssetEntry>* out, std::string* error = nullptr);

// Reads a model .meta's import settings; missing fields are the defaults.
// False (with `error`) for an unreadable file, or a setting of the wrong JSON
// type or out of range ("scale" not a positive finite number, "tangents" not
// "auto" or "generate"). A missing file gives the defaults and true.
bool ReadModelImportSettings(const char* metaPath, ModelImportSettings* out, std::string* error = nullptr);

// Replaces the sub-asset list (marking the model imported), keeping
// everything else in the file. `meta` is the container.
bool WriteModelMeta(const char* metaPath, const AssetMeta& meta, const std::vector<SubAssetEntry>& subAssets);

// Replaces the import settings, keeping everything else.
bool WriteModelMetaWithSettings(const char* metaPath, const AssetMeta& meta, const ModelImportSettings& settings);

// What WriteMeta does for a model: writes `meta`'s uuid and type and keeps
// the rest. A file without a sub-asset list stays without one — never an
// empty one, which would mean "imported, and empty" and stop the scanner
// from importing the file.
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