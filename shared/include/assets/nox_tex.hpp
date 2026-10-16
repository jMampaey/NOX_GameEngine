#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// The .noxtex cooked texture format.
///
/// **File layout** (no padding between sections):
/// | Section        | Size                                                    |
/// |----------------|---------------------------------------------------------|
/// | NoxTexHeader   | 48 bytes, always at byte 0                              |
/// | uint8_t[]      | NoxTexDataBytes(width, height, mipCount) bytes of RGBA8 |
///
/// The pixel data is every mip level, largest first, each one tightly packed
/// (`NoxTexMipWidth(width, level) * NoxTexMipHeight(height, level) * 4`
/// bytes, no row padding). Loading is one fread after the header: no
/// parsing, no dynamic offsets. The cooker (engine.cooker.exe) is the only
/// tool that writes this format; the runtime engine never reads source image
/// files directly.
///
/// The header carries the asset's AssetID. TextureLoader compares it with the
/// ID it was asked for, so a stray or mis-copied cooked file is rejected
/// instead of silently loaded as the wrong asset.
///
/// **Colour space:** NOX_TEX_FLAG_SRGB marks colour data (albedo, UI art):
/// the renderer samples it through an sRGB view, so shaders get linear
/// values. Without the flag the pixels are data (normal, roughness, masks)
/// and are sampled as stored. NOX_TEX_FLAG_NORMAL marks a normal map (its
/// mips were renormalised). Both come from the source's `.meta` (`"usage"`).
///
/// **Versioning:** bump NOX_TEX_VERSION on any incompatible layout change and
/// re-run the cooker. TextureLoader rejects files with a mismatched version;
/// the asset scanner re-cooks them automatically.

/// Magic number at the start of every .noxtex file ('NTEX' in little-endian).
constexpr uint32_t NOX_TEX_MAGIC   = 0x5845544E;

/// Current .noxtex version. v2: header gained AssetID. v3: flags (colour
/// space). v4: mip chain (mipCount, every level after the header).
constexpr uint32_t NOX_TEX_VERSION = 4;

/// NoxTexHeader::flags bit: the pixels are sRGB-encoded colour.
constexpr uint32_t NOX_TEX_FLAG_SRGB   = 1u << 0;
/// NoxTexHeader::flags bit: the pixels are a tangent-space normal map.
constexpr uint32_t NOX_TEX_FLAG_NORMAL = 1u << 1;

/// Header at the start of every .noxtex file. Pixel data follows immediately.
struct NoxTexHeader {
    uint32_t magic;       ///< Must equal NOX_TEX_MAGIC.
    uint32_t version;     ///< Must equal NOX_TEX_VERSION.
    uint32_t width;       ///< Width of mip 0 in pixels.
    uint32_t height;      ///< Height of mip 0 in pixels.
    AssetID  id;          ///< The asset this file was cooked from (INVALID_ASSET only in transitional cooks).
    uint32_t flags;       ///< NOX_TEX_FLAG_* bits.
    uint32_t mipCount;    ///< Number of mip levels that follow; 0 is read as 1.
    uint32_t reserved[2]; ///< Zero; room for compression later without a layout change.
};
static_assert(sizeof(NoxTexHeader) == 48, "NoxTexHeader must be 48 bytes");

/// Width of a mip level: the base width halved per level, at least 1.
/// @param width Width of mip 0.
/// @param level Mip level.
/// @return The level's width in pixels.
constexpr uint32_t NoxTexMipWidth(const uint32_t width, const uint32_t level) {
    const uint32_t w = level >= 32 ? 0u : width >> level;
    return w > 0 ? w : 1u;
}

/// Height of a mip level: the base height halved per level, at least 1.
/// @param height Height of mip 0.
/// @param level  Mip level.
/// @return The level's height in pixels.
constexpr uint32_t NoxTexMipHeight(const uint32_t height, const uint32_t level) {
    const uint32_t h = level >= 32 ? 0u : height >> level;
    return h > 0 ? h : 1u;
}

/// Number of levels in a full mip chain, down to 1x1.
/// @param width  Width of mip 0.
/// @param height Height of mip 0.
/// @return The level count (1 for a 1x1 image, 0 for an empty one).
constexpr uint32_t NoxTexFullMipCount(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return 0;
    uint32_t count = 1;
    while (width > 1 || height > 1) {
        width  = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
        ++count;
    }
    return count;
}

/// Bytes of RGBA8 pixel data for @p mipCount levels, tightly packed.
/// @param width    Width of mip 0.
/// @param height   Height of mip 0.
/// @param mipCount Number of levels.
/// @return The total size in bytes.
constexpr uint64_t NoxTexDataBytes(const uint32_t width, const uint32_t height, const uint32_t mipCount) {
    uint64_t bytes = 0;
    for (uint32_t level = 0; level < mipCount; ++level)
        bytes += static_cast<uint64_t>(NoxTexMipWidth(width, level)) * NoxTexMipHeight(height, level) * 4;
    return bytes;
}