#pragma once

#include "asset_meta.hpp"

#include <cstdint>
#include <vector>

/// @file
/// Mip chain generation for the texture cook (PBR Step 1).
///
/// Pure CPU code with no file or GPU access, so the tests drive it directly.
///
/// **Filter:** a box filter. Destination pixel x of a level covers the source
/// range `[x*sw/dw, ((x+1)*sw + dw-1)/dw)`, so odd and non-power-of-two sizes
/// are handled: for an odd width a destination pixel averages up to three
/// source pixels instead of silently dropping the last column.
///
/// **By usage:**
/// - Color: RGB is decoded from sRGB, averaged in linear space and encoded
///   again. Averaging the encoded bytes would make every mip too dark.
/// - Data: every channel is averaged as stored.
/// - Normal: RGB is decoded to a [-1, 1] vector, the vectors are averaged and
///   renormalised (a zero average becomes +Z), then encoded again.
/// Alpha is always averaged as stored.
///
/// Every level is built from the level above it, not from mip 0.
namespace TextureMips {

    /// Downsamples one RGBA8 level into the next.
    /// @param src     `srcWidth * srcHeight * 4` bytes.
    /// @param srcWidth  Source width.
    /// @param srcHeight Source height.
    /// @param[out] dst  Receives `dstWidth * dstHeight * 4` bytes.
    /// @param dstWidth  Destination width (at least 1, at most srcWidth).
    /// @param dstHeight Destination height (at least 1, at most srcHeight).
    /// @param usage     How the pixels are averaged.
    void Downsample(const uint8_t* src, uint32_t srcWidth, uint32_t srcHeight, uint8_t* dst, uint32_t dstWidth,
                    uint32_t dstHeight, TextureUsage usage);

    /// Inverts the green channel of an RGBA8 image in place (DirectX-style
    /// normal maps to the engine's +Y convention).
    /// @param rgba       `pixelCount * 4` bytes.
    /// @param pixelCount Number of pixels.
    void FlipGreen(uint8_t* rgba, uint64_t pixelCount);

    /// Builds the full mip chain, down to 1x1.
    /// @param rgba      Mip 0, `width * height * 4` bytes; not modified.
    /// @param width     Width of mip 0.
    /// @param height    Height of mip 0.
    /// @param usage     How the levels are averaged.
    /// @param flipGreen Invert green in mip 0 before building the chain.
    /// @param[out] outMipCount Receives the level count; may be null.
    /// @return Every level, largest first, tightly packed (the .noxtex
    ///         layout); empty for a null image or a zero size.
    std::vector<uint8_t> BuildChain(const uint8_t* rgba, uint32_t width, uint32_t height, TextureUsage usage,
                                    bool flipGreen, uint32_t* outMipCount = nullptr);

    /// sRGB-encoded byte to linear [0, 1] (exact curve, table based).
    /// @param value Encoded value.
    /// @return The linear value.
    float SrgbToLinear(uint8_t value);

    /// Linear [0, 1] to an sRGB-encoded byte, rounded to nearest.
    /// @param value Linear value; clamped to [0, 1].
    /// @return The encoded value.
    uint8_t LinearToSrgb(float value);

} // namespace TextureMips