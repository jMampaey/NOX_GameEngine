#pragma once
#include <cstdint>

#include "asset_id.hpp"

// ── Materials: .noxmat source and .noxmtl cooked format (Phase 19) ────────
//
// SOURCE — "<name>.noxmat" in game/assets, small JSON a person can read, diff
// and merge (written by the editor, read by the cooker only):
//
//   {
//     "format": "noxmat",
//     "version": 1,
//     "texture": "e40e…-…" | null,
//     "tint": "FFFFFFFF"
//   }
//
// The material's name is its file name, like every asset. Unknown keys are an
// error (a typo shouldn't silently fall back to a default).
//
// COOKED — "<cookedDir>/<uuid>.noxmtl", one fixed 48-byte NoxMatFile and
// nothing else. Binary rather than a copy of the JSON because the runtime
// side (MaterialRegistry in engine.core) is kept free of nlohmann-json, and
// because the magic/version header lets the scanner spot stale cooks the same
// way it does for .noxmesh and .noxtex. The cooked extension differs from the
// source's so the two can never be mistaken for each other.
//
// Versioning: bump NOXMAT_SOURCE_VERSION when the JSON changes (the cooker
// rejects newer files with a clear message); bump NOX_MAT_VERSION when the
// binary layout changes (stale cooks are redone).

constexpr const char* NOXMAT_SOURCE_EXTENSION = ".noxmat";
constexpr uint32_t    NOXMAT_SOURCE_VERSION   = 1;

constexpr uint32_t NOX_MAT_MAGIC   = 0x54414D4E; // 'NMAT' in little-endian
constexpr uint32_t NOX_MAT_VERSION = 1;

struct NoxMatFile {
    uint32_t magic;    // must equal NOX_MAT_MAGIC
    uint32_t version;  // must equal NOX_MAT_VERSION
    AssetID  id;       // the material this file was cooked from
    AssetID  texture;  // INVALID_ASSET = untextured
    uint32_t tint;     // packed RGBA, as MaterialAsset::tint
    uint32_t reserved; // 0; keeps the struct a multiple of 8
};
static_assert(sizeof(NoxMatFile) == 48, "NoxMatFile must be 48 bytes");