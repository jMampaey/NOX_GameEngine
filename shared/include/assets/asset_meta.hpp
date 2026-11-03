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
///   "usage": "color",
///   "flipGreen": false,
///   "metaVersion": 1
/// }
/// @endcode
///
/// A model's meta (.gltf / .glb, AssetType::Model) also lists the assets
/// inside the file, each with its own UUID:
/// @code{.json}
/// {
///   "uuid": "...",
///   "type": "model",
///   "subAssets": [ { "key": "mesh:Crate", "uuid": "...", "type": "mesh" } ],
///   "metaVersion": 1
/// }
/// @endcode
/// That list is read and written by the cooker's model_meta.hpp (it needs
/// std::vector, which this header must not expose). ReadMeta ignores it;
/// WriteMeta on a model keeps the list already in the file.
///
/// **Import settings** (textures only, all optional when reading):
/// - `"usage"` (`"color"` | `"data"` | `"normal"`, default `"color"`): what
///   the pixels are. **color** (albedo, emissive, UI art) is sRGB-encoded:
///   sampled through an sRGB view and its mips averaged in linear space.
///   **data** (roughness, metallic, occlusion, masks) is sampled as stored.
///   **normal** is a tangent-space normal map: linear, and every mip level is
///   renormalised.
/// - `"flipGreen"` (bool, default false): invert the green channel when
///   cooking. The engine expects +Y (OpenGL / glTF) normal maps; set this for
///   DirectX-style (-Y) ones.
/// - `"srgb"` (bool): the setting `"usage"` replaced. Still read when there is
///   no `"usage"`: true is color, false is data. Never written any more.
///
/// Changing a setting makes the .meta newer than the cooked file, so the
/// asset is re-cooked.
///
/// **Reading**
/// - Unknown extra fields are ignored, so future importer settings (mesh
///   scale, OBJ handedness override, ...) don't break older readers.
/// - A known setting with the wrong JSON type or an unknown value is
///   Malformed, not ignored: a typo like `"srgb": "false"` or
///   `"usage": "colour"` must not silently mean the default.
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

/// What a texture's pixels are; decides colour space and mip filtering.
enum class TextureUsage : uint8_t {
    Color,  ///< sRGB-encoded colour: albedo, emissive, UI art.
    Data,   ///< Linear data: roughness, metallic, occlusion, masks.
    Normal, ///< Tangent-space normal map: linear, mips renormalised.
};

/// Contents of a .meta file.
struct AssetMeta {
    AssetID   id   = INVALID_ASSET;   ///< The asset's permanent ID.
    AssetType type = AssetType::Mesh; ///< The asset's type.

    /// Textures only: what the pixels are. Ignored, and not written, for other types.
    TextureUsage usage = TextureUsage::Color;
    /// Textures only: invert the green channel when cooking (DirectX-style
    /// normal maps). Ignored, and not written, for other types.
    bool flipGreen = false;

    /// Whether the texture is sampled through an sRGB view.
    /// @return True for TextureUsage::Color.
    [[nodiscard]] bool IsSrgb() const { return usage == TextureUsage::Color; }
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

/// Returns the name used for a texture usage in .meta files.
/// @param usage Texture usage.
/// @return "color", "data" or "normal", or nullptr for an out-of-range value.
const char* TextureUsageName(TextureUsage usage);

/// Looks up a texture usage by name; the inverse of TextureUsageName() (exact, case-sensitive).
/// @param name     Name to look up.
/// @param[out] out Receives the usage; untouched on failure.
/// @return False if no usage has that name.
bool TextureUsageFromName(const char* name, TextureUsage* out);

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
///
/// For a model, the "subAssets" list already in the file is kept.
/// @param metaPath Path to the .meta file.
/// @param meta     Contents to write; an invalid ID, unknown type or unknown usage is refused.
/// @return False on any failure; the previous file, if any, is then left as it was.
bool WriteMeta(const char* metaPath, const AssetMeta& meta);