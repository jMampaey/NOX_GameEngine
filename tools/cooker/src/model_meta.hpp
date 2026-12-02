#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Model .meta: settings, sub-assets, material remap (glTF import) ───────
//
// A model source (.gltf / .glb) is one AssetType::Model container plus the
// assets inside it (D2, D9). Its .meta keeps the container's own uuid and
// type, its import settings, the sub-assets (each with a key that is stable
// across re-exports) and the materials the user has extracted:
//
//   {
//     "uuid": "<container>",
//     "type": "model",
//     "scale": 1,
//     "tangents": "auto",
//     "importMaterials": true,
//     "subAssets": [
//       { "key": "mesh:Crate",       "uuid": "<mesh>",     "type": "mesh" },
//       { "key": "skeleton:Armature","uuid": "<skeleton>", "type": "skeleton" },
//       { "key": "anim:Run",         "uuid": "<clip>",     "type": "animation" },
//       { "key": "texture:Wood_N",   "uuid": "<texture>",  "type": "texture",
//         "usage": "normal", "flipGreen": false },
//       { "key": "texture#3",        "uuid": "<texture>",  "type": "texture",
//         "usage": "color", "flipGreen": false, "label": "Wood · base colour" },
//       { "key": "material:Wood",    "uuid": "<material>", "type": "material" }
//     ],
//     "importVersion": 2,
//     "materialRemap": [
//       { "key": "material:Wood", "uuid": "<an extracted .noxmat asset>" }
//     ],
//     "clips": {
//       "anim:Attack": { "notifies": [ { "time": 0.35, "name": "Hit" } ] }
//     },
//     "metaVersion": 1
//   }
//
// Every field after "type" is optional, so metaVersion stays 1: ReadMeta (and
// older engines) ignore them. The settings are always written, so they can be
// seen and edited; changing one makes the .meta newer than the cooked files,
// so the model's sub-assets are re-cooked.
//
// "usage" / "flipGreen" are a texture sub-asset's import settings, as in a
// texture's own .meta; they are written only for textures. "label" (E6) is
// what the editor shows for a sub-asset whose key says little (an unnamed
// texture: "texture#3"); the import writes it, and it is written only when
// set. Never an identity: references go by UUID, matching by key.
//
// "materialRemap" (Extract Materials, D9): a glTF material whose key is
// listed is drawn with that .noxmat instead of the embedded material. The
// .noxmat is a normal asset the user edits; a re-import never touches it.
// The "materials" list written by the first step-5 version is ignored, and
// dropped the next time the file is written.
//
// "clips" (Skeletal animation, step 5): per clip sub-asset key, the notifies
// cooked into its .noxanim (D7). A notify's time is seconds from the clip's
// start (finite, >= 0; the cook clamps it to the clip's duration) and its
// name is 1 .. NOX_NOTIFY_NAME_SIZE - 1 bytes. Clips without notifies are not
// written; the object is written only when some clip has one. Keys are kept
// even when the clip is gone from the file (a re-export that renames a clip
// shouldn't silently lose its notifies), and they don't need to be sub-assets.
//
// Writes keep what they aren't about: every helper below reads the whole
// file, changes its part and writes everything back. None of them overwrites
// a file that can't be read (a hand-edit typo must be fixed, not lost).
//
// Cooker-internal (std::vector / std::string), never in a shared header.

// What the import puts in a model's .meta; bumped when that changes (a new
// kind of sub-asset, labels), so models imported before are re-imported once
// — keeping their UUIDs — without anyone touching the file:
//   0  no "importVersion": meshes only (steps 2-5). Also written on purpose
//      to have a model re-imported on the next scan — a setting changed
//      that changes the sub-asset list (importMaterials)
//   1  textures and materials as sub-assets, labels (5b, 6a)
//   2  skeletons and animation clips as sub-assets (Skeletal animation, step 1)
constexpr uint32_t kModelImportVersion = 2;

struct SubAssetEntry {
    std::string  key;                          // "mesh:<name>", "texture#<index>", ... (unique in the model)
    AssetID      id;
    AssetType    type      = AssetType::Mesh;
    TextureUsage usage     = TextureUsage::Color; // textures only
    bool         flipGreen = false;               // textures only
    std::string  label;                           // what the editor shows instead of the key (E6); may be empty

    bool operator==(const SubAssetEntry& other) const {
        return key == other.key && id == other.id && type == other.type && usage == other.usage &&
               flipGreen == other.flipGreen && label == other.label;
    }
};

// One glTF material drawn with an extracted .noxmat instead
struct MaterialRef {
    std::string key; // "material:<name>" or "material#<index>" (ModelMaterialKeys)
    AssetID     id;  // the .noxmat's AssetID

    bool operator==(const MaterialRef& other) const { return key == other.key && id == other.id; }
};

// One notify of a clip (D7)
struct ClipNotify {
    float       time = 0.f; // seconds from the clip's start
    std::string name;       // what game code compares (by NoxNotifyHash)

    bool operator==(const ClipNotify& other) const { return time == other.time && name == other.name; }
};

// What the .meta says about one clip sub-asset
struct ClipSettings {
    std::string             key;      // the clip sub-asset's key ("anim:<name>" / "anim#<index>")
    std::vector<ClipNotify> notifies; // any order in memory; written sorted by time

    bool operator==(const ClipSettings& other) const { return key == other.key && notifies == other.notifies; }
};

// True for a notify the .meta may hold (finite time >= 0, a name of 1 ..
// NOX_NOTIFY_NAME_SIZE - 1 bytes). `error` says what's wrong.
bool IsValidClipNotify(const ClipNotify& notify, std::string* error = nullptr);

// Where a model's tangents come from (D7)
enum class ModelTangents : uint8_t {
    Auto,     // "auto": the file's, when every primitive of the mesh has them; else MikkTSpace
    Generate, // "generate": always MikkTSpace, ignoring the file's
};

struct ModelImportSettings {
    float         scale           = 1.f;  // "scale": uniform, after the node transform; finite and > 0
    ModelTangents tangents        = ModelTangents::Auto;
    bool          importMaterials = true; // "importMaterials": the model's materials and textures

    bool operator==(const ModelImportSettings& other) const {
        return scale == other.scale && tangents == other.tangents && importMaterials == other.importMaterials;
    }
};

// The whole model .meta
struct ModelMetaData {
    AssetMeta                  container;            // uuid and type (AssetType::Model)
    ModelImportSettings        settings;
    bool                       hasSubAssets = false; // false: never imported ("subAssets" absent)
    uint32_t                   importVersion = 0;    // "importVersion": what import wrote the list (kModelImportVersion)
    std::vector<SubAssetEntry> subAssets;
    std::vector<MaterialRef>   materialRemap;
    std::vector<ClipSettings>  clips;                // "clips": notifies per clip key

    // The settings of the clip with `key`, or nullptr
    [[nodiscard]] const ClipSettings* FindClip(const std::string& key) const {
        for (const ClipSettings& clip : clips)
            if (clip.key == key) return &clip;
        return nullptr;
    }

    // The sub-asset with `key`, or nullptr
    [[nodiscard]] const SubAssetEntry* Find(const std::string& key) const {
        for (const SubAssetEntry& entry : subAssets)
            if (entry.key == key) return &entry;
        return nullptr;
    }
};

enum class SubAssetReadResult : uint8_t {
    Ok,        // the list was read (it may be empty)
    Absent,    // no "subAssets" field yet: the model was never imported
    NotFound,  // no .meta file
    Malformed, // not JSON, a bad setting, or a bad entry: not an array of
               // { key, uuid[, type] }, an empty key, an invalid UUID, an
               // unknown or non-sub-asset type, a key or UUID that
               // appears twice in a list, or a bad "clips" entry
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

// Sets a texture sub-asset's import settings, keeping everything else (the
// editor's usage field). False if `key` isn't a texture sub-asset.
bool WriteModelMetaWithTextureSettings(const char* metaPath, const AssetMeta& meta, const std::string& key,
                                       TextureUsage usage, bool flipGreen);

// Replaces the material remap (Extract Materials), keeping everything else.
bool WriteModelMetaWithRemap(const char* metaPath, const AssetMeta& meta, const std::vector<MaterialRef>& remap);

// Replaces one clip's notifies, keeping everything else (Import Settings).
// An empty list removes the clip's entry. False for an invalid notify or an
// empty key, without writing.
bool WriteModelMetaWithClipNotifies(const char* metaPath, const AssetMeta& meta, const std::string& key,
                                    const std::vector<ClipNotify>& notifies);

// What WriteMeta does for a model: writes `meta`'s uuid and type and keeps
// the rest. A file without a sub-asset list stays without one — never an
// empty one, which would mean "imported, and empty" and stop the scanner
// from importing the file.
bool WriteModelMetaKeepingSubAssets(const char* metaPath, const AssetMeta& meta);

// The sub-assets of one type after an import: one entry per key, in `keys`
// order. A key that `existing` already has (with that type) is kept as it is
// — its UUID, so every scene and material reference to it, and its settings;
// a new key gets a new UUID and default settings; keys that are no longer in
// the file are dropped.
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