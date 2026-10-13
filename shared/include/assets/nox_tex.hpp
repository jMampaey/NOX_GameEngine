#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// The .noxtex cooked texture format.
///
/// **File layout** (no padding between sections):
/// | Section        | Size                                            |
/// |----------------|-------------------------------------------------|
/// | NoxTexHeader   | 32 bytes, always at byte 0                      |
/// | uint8_t[]      | `width * height * 4` bytes of RGBA8 pixel data  |
///
/// Loading is one fread after the header: no parsing, no dynamic offsets.
/// The cooker (engine.cooker.exe) is the only tool that writes this format;
/// the runtime engine never reads source image files directly.
///
/// The header carries the asset's AssetID. TextureLoader compares it with the
/// ID it was asked for, so a stray or mis-copied cooked file is rejected
/// instead of silently loaded as the wrong asset.
///
/// **Versioning:** bump NOX_TEX_VERSION on any incompatible layout change and
/// re-run the cooker. TextureLoader rejects files with a mismatched version.

/// Magic number at the start of every .noxtex file ('NTEX' in little-endian).
constexpr uint32_t NOX_TEX_MAGIC   = 0x5845544E;

/// Current .noxtex version. v2: header gained AssetID.
constexpr uint32_t NOX_TEX_VERSION = 2;

/// Header at the start of every .noxtex file. Pixel data follows immediately.
struct NoxTexHeader {
    uint32_t magic;   ///< Must equal NOX_TEX_MAGIC.
    uint32_t version; ///< Must equal NOX_TEX_VERSION.
    uint32_t width;   ///< Texture width in pixels.
    uint32_t height;  ///< Texture height in pixels.
    AssetID  id;      ///< The asset this file was cooked from (INVALID_ASSET only in transitional cooks).
};
static_assert(sizeof(NoxTexHeader) == 32, "NoxTexHeader must be 32 bytes");