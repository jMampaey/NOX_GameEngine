#pragma once

#include "asset_id.hpp"
#include "imported_scene.hpp"
#include "model_meta.hpp"
#include "nox_mesh.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Model cook (roadmap: glTF import, steps 4 and 5b) ──────────────────────
//
// Turns one ImportedMesh into the vertices, indices and submesh table of a
// .noxmesh v5, and cooks a model's meshes to their UUID-named files.
//
// BuildModelMesh, in order:
//   1. Every primitive is appended to one vertex / index buffer; each becomes
//      one submesh, in file order (D3), whose default material is its glTF
//      material's sub-asset, or the extracted .noxmat it is remapped to
//      (`materialIds`, by the scene's material index: ModelMaterialIds). No
//      material, or importMaterials off: INVALID_ASSET, the white fallback.
//   2. The node transform is baked (D5), then the import scale (D7):
//        position  p * M * scale        (row vectors, like Math::TRS)
//        normal    n * inverse-transpose of M's 3x3, renormalised
//        tangent   t.xyz * M's 3x3, renormalised
//      A mirroring transform (negative determinant) would turn every
//      triangle inside out, so the winding of every triangle is reversed and
//      every tangent's w flipped, which keeps the bitangent pointing where the
//      texture's +V does.
//   3. Tangents: kept from the file with ModelTangents::Auto when every
//      primitive had them; otherwise generated with MikkTSpace on the baked
//      vertices (MeshTangents, as for OBJ), which may split vertices at seams
//      but keeps every triangle in its place, so the submesh ranges hold.
//
// Fails (with `error`) for a mesh without primitives, or a transform that
// isn't usable: not finite, or singular (a zero scale on some axis).
//
// The cook functions read everything from disk (the model and its .meta)
// and log their errors, like the other cooks in cooker.hpp. Each sub-asset
// (mesh, texture, material) is a separate asset with its own file, so the
// scanner parses a model once per sub-asset; that keeps the asset pipeline
// unchanged (one change, one cook, one EVENT_ASSET_UPDATED) at the price of
// re-reading big files.

struct ModelMeshData {
    std::vector<Vertex>     vertices;
    std::vector<uint32_t>   indices;
    std::vector<NoxSubmesh> submeshes;
    bool                    tangentsFromFile = false; // false: MikkTSpace
};

bool BuildModelMesh(const ImportedMesh& mesh, const ModelImportSettings& settings, ModelMeshData* out,
                    std::string* error = nullptr, const std::vector<AssetID>* materialIds = nullptr);

// Writes a .noxmesh v5 (shared with CookMesh): header, table, vertices, indices.
bool WriteNoxMesh(const char* dst, AssetID id, const std::vector<Vertex>& vertices,
                  const std::vector<uint32_t>& indices, const std::vector<NoxSubmesh>& submeshes);

// Cooks the sub-asset with `key` from the model at `source` to `dst`,
// writing `id` into the header: a mesh (as CookModelMesh), an embedded
// texture (CookTextureFromMemory, with the sub-asset's usage) or an embedded
// material (BuildModelMaterial, WriteCookedMaterial). The settings come from
// "<source>.meta", which must list `key`. What the scanner calls.
bool CookModelSubAsset(const char* source, const std::string& key, AssetID id, const char* dst);

// Cooks the mesh with `key` from the model at `source` (its import settings
// from "<source>.meta") to `dst`, writing `id` into the header.
bool CookModelMesh(const char* source, const std::string& key, AssetID id, const char* dst);

struct CookModelResult {
    uint32_t cooked = 0; // sub-assets written
    uint32_t failed = 0; // sub-assets that failed (logged)
};

// Cooks every sub-asset the model's .meta lists to "<cookedDir>/<uuid>.<ext>",
// parsing the file once — for CookAll and CookSourceFile. A model that was
// never imported (no "subAssets" list) is imported first, as the scanner
// would (model_import.hpp), and its list is written to the .meta. False if
// the file can't be parsed, the .meta can't be read or written, or any
// sub-asset failed.
bool CookModel(const char* source, const AssetMeta& meta, const char* cookedDir, CookModelResult* result = nullptr);