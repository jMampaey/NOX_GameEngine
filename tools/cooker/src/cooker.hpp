#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"
#include "nox_mat.hpp"

#include <cstdint>
#include <string>

// ── Shared cook functions ──────────────────────────────────────────────────
//
// Used by both engine.cooker.exe (CLI) and AssetWatcher (in-editor).
// This is the single implementation of the OBJ → .noxmesh and
// image → .noxtex pipelines — no duplication between the two sites.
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

// Cook a single .noxmat material source to a .noxmtl binary (Phase 19).
bool CookMaterial(const char* src, AssetID id, const char* dst);

// The cook for this asset type — the one place that maps a type to its
// pipeline, so callers don't each pick between Mesh and Texture.
bool CookByType(AssetType type, const char* src, AssetID id, const char* dst);

// ── Material source (.noxmat, Phase 19) ────────────────────────────────────
// Parsing and writing the JSON live here so the cooker, the watcher's
// material requests (Step 4) and the tests share one implementation.

struct MaterialSource {
    AssetID  texture = INVALID_ASSET; // null in the file
    uint32_t tint    = 0xFFFFFFFF;
};

// Parse .noxmat text. False with *error (if non-null) naming the problem:
// not JSON, not an object, wrong "format", missing or newer "version",
// a malformed texture UUID, a tint that isn't 8 hex digits, an unknown key.
// "texture" and "tint" may be left out (null, FFFFFFFF).
bool ParseMaterialSource(const std::string& text, MaterialSource* out, std::string* error);

// The canonical .noxmat text for a material (stable key order, uppercase
// tint, trailing newline) — what the editor writes.
std::string WriteMaterialSource(const MaterialSource& material);

// ── UUID-based cooking (Phase 13) ──────────────────────────────────────────

// Asset type from a source file's extension (case-insensitive):
// .obj → Mesh; .png / .jpg / .jpeg / .tga → Texture; .noxmat → Material.
// False for anything else.
bool AssetTypeFromSourcePath(const char* sourcePath, AssetType* out);

// Reads "<src>.meta", or creates it with a new UUID when there is none.
// Fails — and never overwrites the file — when the existing meta is
// malformed, from a newer engine, or declares a different asset type than the
// source's extension: those need a human, because replacing the meta would
// silently change the asset's identity.
bool ResolveSourceMeta(const char* src, AssetMeta* out);

// Resolves the meta and cooks the source to "<cookedDir>/<uuid>.noxmesh|.noxtex|.noxmtl",
// creating cookedDir if needed. outId (optional) receives the asset's ID.
bool CookSourceFile(const char* src, const char* cookedDir, AssetID* outId = nullptr);

struct CookAllResult {
    uint32_t cooked     = 0; // sources cooked successfully
    uint32_t failed     = 0; // sources whose meta or cook failed
    uint32_t duplicates = 0; // sources skipped because another file already has their UUID
};

// Cooks every supported source under sourceRoot, recursively — the batch mode
// behind "engine.cooker.exe --all", used by CI. Two sources sharing a UUID
// (a file copied together with its .meta) are reported; only the first one is
// cooked. Resolving duplicates is the editor's job (Phase 13, Decision 8), so
// a batch cook never rewrites an existing .meta. Returns true only if nothing
// failed and there were no duplicates.
bool CookAll(const char* sourceRoot, const char* cookedDir, CookAllResult* outResult = nullptr);