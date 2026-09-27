#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"

#include <cstdint>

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

// Cook a single image file (.png / .jpg / .jpeg / .tga) to a .noxtex binary.
bool CookTexture(const char* src, AssetID id, const char* dst);

// ── UUID-based cooking (Phase 13) ──────────────────────────────────────────

// Asset type from a source file's extension (case-insensitive):
// .obj → Mesh; .png / .jpg / .jpeg / .tga → Texture. False for anything else.
bool AssetTypeFromSourcePath(const char* sourcePath, AssetType* out);

// Reads "<src>.meta", or creates it with a new UUID when there is none.
// Fails — and never overwrites the file — when the existing meta is
// malformed, from a newer engine, or declares a different asset type than the
// source's extension: those need a human, because replacing the meta would
// silently change the asset's identity.
bool ResolveSourceMeta(const char* src, AssetMeta* out);

// Resolves the meta and cooks the source to "<cookedDir>/<uuid>.noxmesh|.noxtex",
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