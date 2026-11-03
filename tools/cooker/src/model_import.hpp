#pragma once

#include "imported_scene.hpp"
#include "model_meta.hpp"
#include "nox_mat.hpp"

#include <string>
#include <vector>

// ── Model import: materials and textures (roadmap: glTF import, step 5) ────
//
// What happens to a model's materials and images when it is (re)imported —
// by the scanner on the watcher thread (the only writer of the source tree),
// or by CookModel for a model that was never imported. Next to the model
// "props/crate.glb":
//
//   props/crate_textures/<image>.png   images embedded in the file (a .glb's
//                                      buffer views, data: URIs), extracted
//   props/crate_materials/<name>.noxmat one per glTF material, with its .meta
//
// Rules:
//   - Images referenced by URI are used where they are: the .png next to the
//     .gltf, already a texture asset. A URI outside the source root, a file
//     that doesn't exist, or a format the cooker can't read (KTX2, WebP) is
//     skipped with a warning; that slot stays empty.
//   - Extracted images belong to the import: written when missing, rewritten
//     when the model's image data changed. The extension comes from the MIME
//     type, or the file's magic bytes (PNG, JPEG).
//   - Every texture a material uses gets a .meta (a new UUID) if it has none,
//     with its usage from the slot (D6): normal → normal; metallic-roughness
//     and occlusion → data; base colour and emissive → color. On the model's
//     first import an existing texture .meta gets that usage too; after that
//     the usage is the user's. An image used in two kinds of slot takes the
//     strictest (normal, then data, then color) and is warned about.
//   - Materials (only with importMaterials): a glTF material whose key isn't
//     in ModelMetaData::materials yet gets a new .noxmat, named after it
//     (made filename-safe; "_2", "_3"... if the name is taken), and a .meta.
//     A material that is already listed is left alone — its .noxmat is the
//     user's, and is never overwritten, even if it was deleted. Keys no
//     longer in the file are dropped from the list; their files stay.
//   - The material's factors are mapped as D6 says, with glTF's linear base
//     colour and emissive colour sRGB-encoded for the .noxmat (the shader
//     decodes them); BLEND becomes opaque and doubleSided is ignored, both
//     with a warning.
//
// Never throws; problems are warnings and the import goes on.

// "material:<name>", or "material#<index>" when the name is empty or not
// unique in the file — the same rule as mesh keys.
std::vector<std::string> ModelMaterialKeys(const ImportedScene& scene);

// The .noxmat contents for a glTF material. `textureIds` is indexed by image
// (ImportedScene::images); an image without a texture asset is INVALID_ASSET.
// Every value is in the range IsValidMaterial accepts. Warnings (blend,
// double-sided) are appended to `warnings` if given.
MaterialData MaterialFromImported(const ImportedMaterial& material, const std::vector<AssetID>& textureIds,
                                  std::vector<std::string>* warnings = nullptr);

// Imports the scene's images and materials for the model at `sourcePath`
// (a full path inside `sourceRoot`). `data` is the model's .meta as read
// (settings, previous material list); its materials list is updated, the
// caller writes it. `firstImport`: the model has never been imported.
// Problems go to `warnings`.
void ImportModelMaterials(const std::string& sourceRoot, const std::string& sourcePath, const ImportedScene& scene,
                          bool firstImport, ModelMetaData* data, std::vector<std::string>* warnings);

// The default material of every primitive's material index, for the cook:
// the .noxmat each scene material was imported as (INVALID_ASSET: none, or
// importMaterials is off).
std::vector<AssetID> ModelMaterialIds(const ImportedScene& scene, const ModelMetaData& data);