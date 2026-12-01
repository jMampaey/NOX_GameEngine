#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"
#include "nox_mat.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ── Shared cook functions ──────────────────────────────────────────────────
//
// Used by both engine.cooker.exe (CLI) and AssetWatcher (in-editor).
// This is the single implementation of the OBJ → .noxmesh and
// image → .noxtex pipelines — no duplication between the two sites.
// (.hdr → .noxenv lives in environment_cook.hpp; CookByType reaches it.)
//
// All functions:
//   - Return true on success, false on any failure (errors are logged)
//   - Are safe to call from any thread (no shared state)

// ── Single-file cooks ──────────────────────────────────────────────────────
// Cook one source file to a cooked file at an explicit path, writing `id` into
// the header. TRANSITIONAL: id may be INVALID_ASSET while the editor's watcher
// still cooks path-named files; Phase 13 Step 3 always passes the real ID.

// Cook a single .obj file to a .noxmesh binary.
bool CookMesh(const char* src, AssetID id, const char* dst);

// Cook a single image file (.png / .jpg / .jpeg / .tga) to a .noxtex binary
// with its full mip chain (TextureMips). The import settings come from
// "<src>.meta" (AssetMeta::usage, AssetMeta::flipGreen); without a readable
// texture meta the defaults are used (colour, green as is).
bool CookTexture(const char* src, AssetID id, const char* dst);

// Same, with the settings given explicitly. usage decides the colour space
// (NOX_TEX_FLAG_SRGB for Color, NOX_TEX_FLAG_NORMAL for Normal) and how the
// mips are averaged; flipGreen inverts green before the mips are built.
bool CookTexture(const char* src, AssetID id, const char* dst, TextureUsage usage, bool flipGreen);

// Shorthand: srgb = true is TextureUsage::Color, false is TextureUsage::Data.
bool CookTexture(const char* src, AssetID id, const char* dst, bool srgb);

// The same cook from an encoded image in memory (PNG / JPEG / TGA bytes) —
// a model's embedded textures (glTF import, D9). `label` names the image in
// the log ("props/crate.glb|texture:Wood").
bool CookTextureFromMemory(const uint8_t* bytes, size_t size, const char* label, AssetID id, const char* dst,
                           TextureUsage usage, bool flipGreen);

// Cook a single .noxmat material source (version 1 or 2) to a .noxmtl v2
// binary (Phase 19; PBR step 3).
bool CookMaterial(const char* src, AssetID id, const char* dst);

// ── Material source (.noxmat, Phase 19; PBR fields since PBR step 3) ──────
// Parsing and writing the JSON live here so the cooker, the watcher's
// material requests and the tests share one implementation. The format is
// documented in nox_mat.hpp.

// A material as read from or written to a .noxmat: the same struct the
// registry holds, so nothing is lost between disk and memory.
using MaterialSource = MaterialData;

// Writes a material as a .noxmtl v2 binary (atomically) — the tail of
// CookMaterial, and the cook of a model's embedded materials (D9).
bool WriteCookedMaterial(const MaterialSource& material, AssetID id, const char* dst);

// The cook for this asset type — the one place that maps a type to its
// pipeline, so callers don't each pick between Mesh and Texture.
bool CookByType(AssetType type, const char* src, AssetID id, const char* dst);

// Parse .noxmat text, version 1 or 2. False with *error (if non-null)
// naming the problem: not JSON, not an object, wrong "format", missing or
// newer "version", an unknown key (for that version), a malformed texture
// UUID or colour, a number of the wrong type or out of range, an unknown
// alphaMode. Every other key may be left out (its default). Version 1's
// "texture" and "tint" become the base colour texture and factor.
bool ParseMaterialSource(const std::string& text, MaterialSource* out, std::string* error);

// The canonical .noxmat text for a material: always version 2, every key in
// a fixed order, uppercase colours, floats in their shortest exact form,
// trailing newline. What the editor writes; parsing it back gives the same
// material and writing that again the same bytes.
std::string WriteMaterialSource(const MaterialSource& material);

// ── UUID-based cooking (Phase 13) ──────────────────────────────────────────

// Asset type from a source file's extension (case-insensitive):
// .obj → Mesh; .png / .jpg / .jpeg / .tga → Texture; .noxmat → Material;
// .gltf / .glb → Model; .hdr → Environment. False for anything else.
bool AssetTypeFromSourcePath(const char* sourcePath, AssetType* out);

// Reads "<src>.meta", or creates it with a new UUID when there is none.
// Fails — and never overwrites the file — when the existing meta is
// malformed, from a newer engine, or declares a different asset type than the
// source's extension: those need a human, because replacing the meta would
// silently change the asset's identity.
bool ResolveSourceMeta(const char* src, AssetMeta* out);

// Resolves the meta and cooks the source to
// "<cookedDir>/<uuid>.noxmesh|.noxtex|.noxmtl|.noxenv", creating cookedDir if
// needed. outId (optional) receives the asset's ID.
// A model cooks every sub-asset (CookModel); outId is the model's.
bool CookSourceFile(const char* src, const char* cookedDir, AssetID* outId = nullptr);

struct CookAllResult {
    uint32_t cooked     = 0; // sources (a model: each sub-asset) cooked successfully
    uint32_t failed     = 0; // sources whose meta or cook failed
    uint32_t duplicates = 0; // sources skipped because another file already has their UUID
};

// One source file with its resolved .meta: what CollectCookSources finds and
// CookSources cooks.
struct CookSource {
    std::string path; // '/' separators, as found under the source root
    AssetMeta   meta;
};

// The first half of CookAll: every supported source under sourceRoot,
// recursively, with its .meta resolved (ResolveSourceMeta: a missing meta is
// created). A source whose meta can't be resolved counts as failed; a second
// source with an already-seen UUID (a file copied together with its .meta)
// counts as a duplicate and is left out — only the first one is kept.
// Returns false only if sourceRoot can't be scanned.
bool CollectCookSources(const char* sourceRoot, std::vector<CookSource>* out, CookAllResult* result);

// The second half: cooks each source to "<cookedDir>/<uuid>.<ext>" (a model:
// every sub-asset), adding to result->cooked / ->failed. Returns true only
// if nothing failed.
bool CookSources(const std::vector<CookSource>& sources, const char* cookedDir, CookAllResult* result);

// Cooks every supported source under sourceRoot, recursively — the batch mode
// behind "engine.cooker.exe --all", used by CI. Collect, then cook. Resolving
// duplicates is the editor's job (Phase 13, Decision 8), so a batch cook never
// rewrites an existing .meta. Returns true only if nothing failed and there
// were no duplicates.
bool CookAll(const char* sourceRoot, const char* cookedDir, CookAllResult* outResult = nullptr);