#pragma once

#include "asset_id.hpp"

#include <cstdint>

/// @file
/// The .meta sidecar file that gives every source asset its permanent AssetID.
///
/// "cube.obj" gets "cube.obj.meta", which holds the asset's AssetID and is
/// committed to Git together with the source file:
/// @code{.json}
/// {
///   "uuid": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
///   "type": "mesh",
///   "metaVersion": 1
/// }
/// @endcode
///
/// A texture's meta also carries its import settings:
/// @code{.json}
/// {
///   "uuid": "...",
///   "type": "texture",
///   "srgb": true,
///   "metaVersion": 1
/// }
/// @endcode
///
/// **Import settings** (textures only, all optional when reading):
/// - `"srgb"` (bool, default true): the pixels are sRGB-encoded colour, e.g.
///   albedo or UI art. Set it to false for data textures (normal maps,
///   roughness, masks). Changing it makes the .meta newer than the cooked
///   file, so the asset is re-cooked.
///
/// **Reading**
/// - Unknown extra fields are ignored, so future importer settings (mesh
///   scale, OBJ handedness override, ...) don't break older readers.
/// - A known setting with the wrong JSON type is Malformed, not ignored: a
///   typo like `"srgb": "false"` must not silently mean true.
/// - A file written by a newer engine (metaVersion > ASSET_META_VERSION) is
///   reported separately from a broken one. The caller must leave it alone
///   rather than regenerate it: regenerating would give the asset a new UUID
///   and break every reference to it.
///
/// **Writing**
/// - Deterministic output (fixed key order, 2-space indent, trailing
///   newline), so rewriting an unchanged meta never shows up as a Git diff.
/// - Written to `<path>.tmp` first and then moved over the real file, so a
///   crash mid-write never leaves a half-written .meta behind.
///
/// Implemented in tools/cooker/src/asset_meta.cpp (engine.cooker.objects).
/// nlohmann-json is used only inside that file and never leaks into a header.

/// The .meta format version this engine writes, and the newest it reads.
/// Adding an optional setting doesn't change it: older readers ignore it.
constexpr uint32_t ASSET_META_VERSION = 1;

/// Contents of a .meta file.
struct AssetMeta {
    AssetID   id   = INVALID_ASSET;   ///< The asset's permanent ID.
    AssetType type = AssetType::Mesh; ///< The asset's type.
    /// Textures only: sRGB-encoded colour (true) or linear data (false).
    /// Ignored, and not written, for other types.
    bool      srgb = true;
};

/// Outcome of ReadMeta().
enum class MetaReadResult : uint8_t {
    Ok,                 ///< The output was filled in.
    NotFound,           ///< No file; the caller may generate a new meta.
    Malformed,          ///< Not valid JSON, or a required field is missing or wrong (logged).
    UnsupportedVersion, ///< Written by a newer engine; leave it untouched (logged).
};

/// Returns the name used for an asset type in .meta files.
/// @param type Asset type.
/// @return The name, e.g. "mesh", or nullptr for an out-of-range value.
const char* AssetTypeName(AssetType type);

/// Looks up an asset type by name; the inverse of AssetTypeName() (exact, case-sensitive).
/// @param name     Name to look up.
/// @param[out] out Receives the type; untouched on failure.
/// @return False if no type has that name.
bool AssetTypeFromName(const char* name, AssetType* out);

/// Builds the .meta path for a source file: `<sourcePath>.meta`.
/// @param[out] out  Receives the path.
/// @param size      Size of @p out.
/// @param sourcePath Path to the source asset.
/// @return False (and an empty string when @p size > 0) for a null source or
///         a buffer that is too small.
bool MakeMetaPath(char* out, uint32_t size, const char* sourcePath);

/// Reads and validates a .meta file.
/// @param metaPath Path to the .meta file.
/// @param[out] out Receives the contents; only written on MetaReadResult::Ok.
/// @return What happened.
MetaReadResult ReadMeta(const char* metaPath, AssetMeta* out);

/// Writes a .meta file atomically (temp file, then replace).
/// @param metaPath Path to the .meta file.
/// @param meta     Contents to write; an invalid ID or unknown type is refused.
/// @return False on any failure; the previous file, if any, is then left as it was.
bool WriteMeta(const char* metaPath, const AssetMeta& meta);