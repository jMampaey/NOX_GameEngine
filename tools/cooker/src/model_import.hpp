#pragma once

#include "imported_scene.hpp"
#include "model_meta.hpp"
#include "nox_mat.hpp"

#include <string>
#include <vector>

// ── Model import: sub-assets, materials and textures (glTF import, D9) ─────
//
// What a model's (re)import decides — by the scanner on the watcher thread,
// or by CookModel for a model that was never imported — and what the cook
// later reads back. Nothing is written next to the model except .meta files:
//
//   - Meshes: one sub-asset per glTF mesh with primitives ("mesh:<name>").
//   - Skeletons and animation clips (model_anim.hpp), whatever
//     importMaterials says.
//   - Embedded images (a .glb's buffer views, data: URIs) that a material
//     uses are texture sub-assets ("texture:<name>", or "texture#<index>"
//     when the name is empty or not unique), cooked from the model's bytes.
//     Only PNG and JPEG (by MIME type or magic bytes); others are skipped
//     with a warning and that slot stays empty.
//     An unnamed image's entry gets a "label" for the editor (E6), from
//     the first material slot that uses it: "Wood · normal".
//   - Every glTF material is a material sub-asset ("material:<name>" /
//     "material#<index>"), cooked from the model (BuildModelMaterial).
//   - Textures and materials only with importMaterials; without it no new
//     ones are added and the meshes have no default materials. Ones imported
//     earlier stay listed (keeping their UUIDs), as does the remap, so the
//     setting can be turned off and on again without losing anything.
//
// Texture usage (D6): normal → normal; metallic-roughness and occlusion →
// data; base colour and emissive → color. An image used in two kinds of slot
// takes the strictest (normal, then data, then color), with a warning.
//   - A new texture sub-asset gets the usage of its slots; a known one keeps
//     the usage in the .meta, which is the user's.
//   - An image referenced by URI is the texture asset next to the .gltf. It
//     gets a .meta (a new UUID) with its slot's usage if it has none; on the
//     model's first import an existing .meta gets that usage too. A URI
//     outside the source root, a missing file, or a format the cooker can't
//     read is skipped with a warning.
//
// Material remap (Extract Materials): the mesh cook uses the remapped
// .noxmat instead of the embedded material. Entries whose material left the
// file are dropped on import (the extracted files stay).
//
// The glTF material's factors are mapped as D6 says, with glTF's linear
// base colour and emissive colour sRGB-encoded (the shader decodes them);
// BLEND becomes opaque and doubleSided is ignored, both with a warning (on
// import, not on every cook).
//
// Never throws; problems are warnings and the import goes on.

// "material:<name>", or "material#<index>" when the name is empty or not
// unique in the file — the same rule as mesh keys.
std::vector<std::string> ModelMaterialKeys(const ImportedScene& scene);

// One entry per image (ImportedScene::images): the texture sub-asset key of
// an embedded PNG / JPEG image that a material uses, "" for every other
// image (referenced by URI, unused, or not decodable).
std::vector<std::string> ModelTextureKeys(const ImportedScene& scene);

// The material contents for a glTF material. `textureIds` is indexed by
// image (ImportedScene::images); an image without a texture asset is
// INVALID_ASSET. Every value is in the range IsValidMaterial accepts.
// Warnings (blend, double-sided) are appended to `warnings` if given.
MaterialData MaterialFromImported(const ImportedMaterial& material, const std::vector<AssetID>& textureIds,
                                  std::vector<std::string>* warnings = nullptr);

// Imports the model at `sourcePath` (a full path inside `sourceRoot`):
// replaces data->subAssets with the scene's meshes, textures and materials
// (known keys keep their UUIDs and settings), prepares URI textures and
// prunes the remap. The caller writes `data`. `firstImport`: the model has
// never been imported. Problems go to `warnings`.
void ImportModel(const std::string& sourceRoot, const std::string& sourcePath, const ImportedScene& scene,
                 bool firstImport, ModelMetaData* data, std::vector<std::string>* warnings);

// ── For the cook (read only: never writes a file) ──────────────────────────

// The texture asset of every image: the texture sub-asset for an embedded
// image, the .meta's UUID of the file next to the model for a URI;
// INVALID_ASSET for neither (or importMaterials off).
std::vector<AssetID> ModelTextureIds(const std::string& sourcePath, const ImportedScene& scene,
                                     const ModelMetaData& data);

// The default material of every scene material index, for the mesh cook:
// the remapped .noxmat if there is one, else the material sub-asset;
// INVALID_ASSET when importMaterials is off.
std::vector<AssetID> ModelMaterialIds(const ImportedScene& scene, const ModelMetaData& data);

// The contents of the material sub-asset with `key`. False if the scene has
// no such material.
bool BuildModelMaterial(const std::string& sourcePath, const ImportedScene& scene, const ModelMetaData& data,
                        const std::string& key, MaterialData* out);

// The embedded image of the texture sub-asset with `key`, or nullptr.
const ImportedImage* FindModelImage(const ImportedScene& scene, const std::string& key);

// ── Extract Materials (glTF import, E4) ────────────────────────────────────
// Watcher-thread only (it writes into the source tree): the editor queues
// these through AssetWatcher.

struct ExtractedMaterial {
    std::string key;  // "material:<name>"
    std::string path; // the new .noxmat, relative to the source root
    AssetID     id;   // its AssetID (in its new .meta)
};

// Writes one .noxmat (and its .meta with a new UUID) per material of the
// model at `modelRelative` into `folderRelative` ("" = the source root), and
// remaps the model's meshes to them in its .meta — the files first, the
// remap last, so a failure never remaps to a file that doesn't exist.
// `keys` picks the materials (empty: all that aren't remapped yet). Names
// come from the materials (file-name-safe; "_2", "_3"... when taken); the
// contents are what the embedded material cooks to, textures included (they
// stay the model's sub-assets). A material that is already remapped is
// skipped. False with *reason when nothing could be done: the model or its
// .meta can't be read, a key isn't one of its materials, or importMaterials
// is off. *out lists what was written.
bool ExtractModelMaterials(const std::string& sourceRoot, const std::string& modelRelative,
                           const std::string& folderRelative, const std::vector<std::string>& keys,
                           std::vector<ExtractedMaterial>* out, std::string* reason);

// Removes `key` from the model's remap, so its meshes use the embedded
// material again. The extracted .noxmat stays (it is the user's file). False
// with *reason if the .meta can't be read or written, or `key` isn't remapped.
bool UseEmbeddedMaterial(const std::string& sourceRoot, const std::string& modelRelative, const std::string& key,
                         std::string* reason);