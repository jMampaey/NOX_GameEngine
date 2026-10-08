#pragma once

#include "asset_id.hpp"

#include <cstdint>

// ── AssetMeta ──────────────────────────────────────────────────────────────
//
// The .meta sidecar file next to every source asset (Phase 13, Decision 4).
// "cube.obj" gets "cube.obj.meta", which holds the asset's permanent AssetID
// and is committed to Git together with the source file:
//
//   {
//     "uuid": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
//     "type": "mesh",
//     "metaVersion": 1
//   }
//
// Reading:
//   - Unknown extra fields are ignored, so future importer settings (sRGB,
//     mesh scale, OBJ handedness override, ...) don't break older readers.
//   - A file written by a NEWER engine (metaVersion > ASSET_META_VERSION) is
//     reported separately from a broken one: the caller must leave it alone
//     rather than regenerate it, because regenerating would give the asset a
//     new UUID and break every reference to it.
//
// Writing:
//   - Deterministic output (fixed key order, 2-space indent, trailing
//     newline), so re-writing an unchanged meta never shows up as a Git diff.
//   - Written to "<path>.tmp" first and then moved over the real file, so a
//     crash mid-write never leaves a half-written .meta behind.
//
// Implemented in tools/cooker/src/asset_meta.cpp (engine.cooker.objects).
// nlohmann-json is used only inside that file and never leaks into a header.

constexpr uint32_t ASSET_META_VERSION = 1;

struct AssetMeta {
    AssetID   id   = INVALID_ASSET;
    AssetType type = AssetType::Mesh;
};

enum class MetaReadResult : uint8_t {
    Ok,                 // *out filled in
    NotFound,           // no file — the caller may generate a new meta
    Malformed,          // not valid JSON, or a required field is missing or wrong (logged)
    UnsupportedVersion, // written by a newer engine — leave it untouched (logged)
};

// "mesh" / "texture". Returns nullptr for an out-of-range value.
const char* AssetTypeName(AssetType type);

// Inverse of AssetTypeName; exact, case-sensitive match. Leaves *out untouched on failure.
bool AssetTypeFromName(const char* name, AssetType* out);

// Writes "<sourcePath>.meta". Returns false (and an empty string when
// size > 0) for a null source or a buffer that is too small.
bool MakeMetaPath(char* out, uint32_t size, const char* sourcePath);

// Reads and validates a .meta file. *out is only written on Ok.
MetaReadResult ReadMeta(const char* metaPath, AssetMeta* out);

// Writes a .meta file atomically (temp file + replace). Refuses an invalid ID
// or an unknown type. Returns false on any failure; the previous file, if
// any, is then left as it was.
bool WriteMeta(const char* metaPath, const AssetMeta& meta);