#pragma once

#include "asset_id.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

/// @file
/// The .noxenv cooked environment format (HDR environment maps and sky, step 1).
///
/// One `.hdr` image (equirectangular, 2:1), cooked into everything image-based
/// lighting needs at runtime:
/// - a **prefiltered specular cubemap**: mip 0 is the image itself (it doubles
///   as the visible sky), every further mip is the image blurred by the GGX
///   lobe of a rougher surface: `roughness = mip / (mipCount - 1)`;
/// - **irradiance as SH9** (L2 spherical harmonics, 9 RGB coefficients),
///   already convolved with the cosine lobe and divided by π: evaluated at a
///   normal (NoxEnvEvalSh) it gives the colour that replaces the hemisphere's
///   `Hemisphere(n)` in diffuse ambient. A uniform environment of radiance L
///   evaluates to L in every direction.
///
/// **File layout** (no padding between sections):
/// | Section      | Size                                              |
/// |--------------|---------------------------------------------------|
/// | NoxEnvHeader | 160 bytes, always at byte 0                       |
/// | uint32_t[]   | NoxEnvDataBytes(faceSize, mipCount) bytes of texels |
///
/// The texels are **face-major**: face 0 with all its mips (largest first),
/// then face 1, ... — the same order as D3D12's cube subresources
/// (`face * mipCount + mip`), so upload is one loop. Each mip is tightly packed
/// (`size * size` texels, no row padding). Faces are in D3D order:
/// +X, -X, +Y, -Y, +Z, -Z (NoxEnvFaceDirection). Each texel is one
/// `R11G11B10_FLOAT` (NoxEnvPack): linear RGB, no alpha.
///
/// **Directions** are engine world space (right-handed, +Y up), and the
/// renderer samples the cube with world directions as they are. In the
/// source image the centre is -Z (forward), +X is a quarter turn to the right,
/// the top row is +Y (NoxEnvEquirectUv).
///
/// The header carries the asset's AssetID: a stray or mis-copied file is
/// rejected instead of loaded as the wrong asset.
///
/// **Versioning:** bump NOX_ENV_VERSION on any incompatible change; the asset
/// scanner re-cooks older files.
///
/// Everything here is header-only (no allocation, no STL containers) so the
/// cooker, the runtime loader and the tests share one definition.

/// Magic number at the start of every .noxenv file ('NENV' in little-endian).
constexpr uint32_t NOX_ENV_MAGIC   = 0x564E454E;
/// Current .noxenv version.
constexpr uint32_t NOX_ENV_VERSION = 1;

/// NoxEnvHeader::format: every texel is DXGI_FORMAT_R11G11B10_FLOAT.
constexpr uint32_t NOX_ENV_FORMAT_R11G11B10F = 1;

/// Number of cube faces.
constexpr uint32_t NOX_ENV_FACE_COUNT = 6;
/// The smallest mip the cooker writes: roughness 1 is stored at this size, not
/// at 1x1, where a cube is too coarse to filter well.
constexpr uint32_t NOX_ENV_MIN_MIP_SIZE = 8;
/// The largest face size the format allows.
constexpr uint32_t NOX_ENV_MAX_FACE_SIZE = 4096;
/// Number of SH9 floats: 9 coefficients × RGB.
constexpr uint32_t NOX_ENV_SH_FLOATS = 27;

/// Header at the start of every .noxenv file. Texels follow immediately.
struct NoxEnvHeader {
    uint32_t magic;    ///< Must equal NOX_ENV_MAGIC.
    uint32_t version;  ///< Must equal NOX_ENV_VERSION.
    AssetID  id;       ///< The asset this file was cooked from.
    uint32_t faceSize; ///< Width and height of mip 0 of each face; a power of two.
    uint32_t mipCount; ///< Must equal NoxEnvMipCount(faceSize).
    uint32_t format;   ///< Must equal NOX_ENV_FORMAT_R11G11B10F.
    uint32_t flags;    ///< Zero; room for later options.
    /// Irradiance (cosine-convolved, divided by π) as SH9: coefficient i's RGB
    /// at [i * 3 + 0..2], in NoxEnvShBasis order.
    float    irradianceSh[NOX_ENV_SH_FLOATS];
    uint32_t reserved[3]; ///< Zero.
};
static_assert(sizeof(NoxEnvHeader) == 160, "NoxEnvHeader must be 160 bytes");

/// Number of mips the cooker writes for a face size: down to
/// NOX_ENV_MIN_MIP_SIZE (512: 512, 256, ..., 8 = 7 mips).
/// @param faceSize Size of mip 0.
/// @return The count (1 for a face no larger than the minimum, 0 for 0).
constexpr uint32_t NoxEnvMipCount(uint32_t faceSize) {
    if (faceSize == 0) return 0;
    uint32_t count = 1;
    while (faceSize > NOX_ENV_MIN_MIP_SIZE) {
        faceSize /= 2;
        ++count;
    }
    return count;
}

/// Size of a mip level: the face size halved per level, at least 1.
/// @param faceSize Size of mip 0.
/// @param mip      Mip level.
/// @return The level's width (= height) in texels.
constexpr uint32_t NoxEnvMipSize(const uint32_t faceSize, const uint32_t mip) {
    const uint32_t s = mip >= 32 ? 0u : faceSize >> mip;
    return s > 0 ? s : 1u;
}

/// Whether a face size is allowed: a power of two from 1 to NOX_ENV_MAX_FACE_SIZE.
/// @param faceSize Size to check.
/// @return True if valid.
constexpr bool NoxEnvIsValidFaceSize(const uint32_t faceSize) {
    return faceSize > 0 && faceSize <= NOX_ENV_MAX_FACE_SIZE && (faceSize & (faceSize - 1)) == 0;
}

/// Bytes of texel data for all faces and mips.
/// @param faceSize Size of mip 0.
/// @param mipCount Number of mips per face.
/// @return The total in bytes (4 per texel).
constexpr uint64_t NoxEnvDataBytes(const uint32_t faceSize, const uint32_t mipCount) {
    uint64_t texels = 0;
    for (uint32_t mip = 0; mip < mipCount; ++mip) {
        const uint64_t s = NoxEnvMipSize(faceSize, mip);
        texels += s * s;
    }
    return texels * NOX_ENV_FACE_COUNT * 4;
}

/// Index of a face's mip in the texel data, in texels from the start.
/// @param faceSize Size of mip 0.
/// @param mipCount Mips per face.
/// @param face     Face 0-5.
/// @param mip      Mip level.
/// @return The offset of the mip's first texel.
constexpr uint64_t NoxEnvTexelOffset(const uint32_t faceSize, const uint32_t mipCount, const uint32_t face,
                                     const uint32_t mip) {
    uint64_t perFace = 0, before = 0;
    for (uint32_t m = 0; m < mipCount; ++m) {
        const uint64_t s = NoxEnvMipSize(faceSize, m);
        if (m < mip) before += s * s;
        perFace += s * s;
    }
    return perFace * face + before;
}

/// Checks a header against the file it came from.
/// @param header   The header as read.
/// @param fileSize Size of the whole file in bytes.
/// @return True if the magic, version, face size, mip count, format and the
///         file size all match.
constexpr bool NoxEnvIsValidHeader(const NoxEnvHeader& header, const uint64_t fileSize) {
    return header.magic == NOX_ENV_MAGIC && header.version == NOX_ENV_VERSION &&
           NoxEnvIsValidFaceSize(header.faceSize) && header.mipCount == NoxEnvMipCount(header.faceSize) &&
           header.format == NOX_ENV_FORMAT_R11G11B10F &&
           fileSize == sizeof(NoxEnvHeader) + NoxEnvDataBytes(header.faceSize, header.mipCount);
}

// ── Directions ─────────────────────────────────────────────────────────────

/// The direction through a point on a cube face, D3D / OpenGL cube convention.
///
/// @p s and @p t run from -1 to 1 across the face: s left to right, t top to
/// bottom (texel rows). The result is not normalised.
/// @param face  Face 0-5: +X, -X, +Y, -Y, +Z, -Z.
/// @param s     Horizontal position, -1 to 1.
/// @param t     Vertical position, -1 (top) to 1.
/// @param[out] out The direction.
inline void NoxEnvFaceDirection(const uint32_t face, const float s, const float t, float out[3]) {
    switch (face) {
        case 0:  out[0] = 1.f;  out[1] = -t;   out[2] = -s;  break; // +X
        case 1:  out[0] = -1.f; out[1] = -t;   out[2] = s;   break; // -X
        case 2:  out[0] = s;    out[1] = 1.f;  out[2] = t;   break; // +Y
        case 3:  out[0] = s;    out[1] = -1.f; out[2] = -t;  break; // -Y
        case 4:  out[0] = s;    out[1] = -t;   out[2] = 1.f; break; // +Z
        default: out[0] = -s;   out[1] = -t;   out[2] = -1.f; break; // -Z
    }
}

/// The face and face position a direction hits; the inverse of NoxEnvFaceDirection.
/// @param d        Direction (any length but zero).
/// @param[out] face The face 0-5.
/// @param[out] s    Horizontal position, -1 to 1.
/// @param[out] t    Vertical position, -1 (top) to 1.
inline void NoxEnvFaceFromDirection(const float d[3], uint32_t* face, float* s, float* t) {
    const float ax = std::fabs(d[0]), ay = std::fabs(d[1]), az = std::fabs(d[2]);
    if (ax >= ay && ax >= az) {
        const float inv = 1.f / ax;
        if (d[0] > 0.f) { *face = 0; *s = -d[2] * inv; }
        else            { *face = 1; *s = d[2] * inv; }
        *t = -d[1] * inv;
    } else if (ay >= az) {
        const float inv = 1.f / ay;
        *s = d[0] * inv;
        if (d[1] > 0.f) { *face = 2; *t = d[2] * inv; }
        else            { *face = 3; *t = -d[2] * inv; }
    } else {
        const float inv = 1.f / az;
        *t = -d[1] * inv;
        if (d[2] > 0.f) { *face = 4; *s = d[0] * inv; }
        else            { *face = 5; *s = -d[0] * inv; }
    }
}

/// Where a direction lands in the equirectangular source image.
///
/// u runs left to right with -Z at the centre (0.5) and +X at 0.75; v runs
/// top (+Y, 0) to bottom (-Y, 1).
/// @param d       Unit direction.
/// @param[out] u  0 to 1.
/// @param[out] v  0 to 1.
inline void NoxEnvEquirectUv(const float d[3], float* u, float* v) {
    constexpr float kPi = 3.14159265358979323846f;
    const float y = d[1] < -1.f ? -1.f : (d[1] > 1.f ? 1.f : d[1]);
    *u = 0.5f + std::atan2(d[0], -d[2]) / (2.f * kPi);
    *v = std::acos(y) / kPi;
}

// ── Spherical harmonics ────────────────────────────────────────────────────

/// The 9 real SH basis functions (bands 0-2) at a unit direction.
///
/// Order: Y00; Y1-1 (y), Y10 (z), Y11 (x); Y2-2 (xy), Y2-1 (yz), Y20, Y21 (xz), Y22.
/// @param d        Unit direction.
/// @param[out] out The 9 values.
inline void NoxEnvShBasis(const float d[3], float out[9]) {
    const float x = d[0], y = d[1], z = d[2];
    out[0] = 0.282095f;
    out[1] = 0.488603f * y;
    out[2] = 0.488603f * z;
    out[3] = 0.488603f * x;
    out[4] = 1.092548f * x * y;
    out[5] = 1.092548f * y * z;
    out[6] = 0.315392f * (3.f * z * z - 1.f);
    out[7] = 1.092548f * x * z;
    out[8] = 0.546274f * (x * x - y * y);
}

/// Evaluates SH9 RGB coefficients at a direction.
/// @param sh       27 floats (NoxEnvHeader::irradianceSh layout).
/// @param d        Unit direction.
/// @param[out] rgb The value.
inline void NoxEnvEvalSh(const float sh[NOX_ENV_SH_FLOATS], const float d[3], float rgb[3]) {
    float basis[9];
    NoxEnvShBasis(d, basis);
    rgb[0] = rgb[1] = rgb[2] = 0.f;
    for (uint32_t i = 0; i < 9; ++i)
        for (uint32_t c = 0; c < 3; ++c) rgb[c] += sh[i * 3 + c] * basis[i];
}

// ── R11G11B10_FLOAT ────────────────────────────────────────────────────────

namespace nox_env_detail {
    // One unsigned small float: 5 exponent bits (bias 15) and `mantissaBits`.
    // Negative and NaN become 0; too large (and +inf) clamp to the largest value.
    inline uint32_t PackUFloat(const float value, const uint32_t mantissaBits) {
        const uint32_t maxEncoded = (30u << mantissaBits) | ((1u << mantissaBits) - 1u);
        if (!(value > 0.f)) return 0; // also NaN
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        const int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFF) - 127;
        if (exponent > 15) return maxEncoded;
        if (exponent < -14) {
            // Denormal: value / 2^-14 in units of 2^-mantissaBits, rounded. A
            // result of 1 << mantissaBits is exactly the smallest normal number
            const float scaled = value * 16384.f * static_cast<float>(1u << mantissaBits);
            return static_cast<uint32_t>(scaled + 0.5f);
        }
        const uint32_t shift    = 23 - mantissaBits;
        uint32_t       mantissa = ((bits & 0x7FFFFF) + (1u << (shift - 1))) >> shift;
        uint32_t       biased   = static_cast<uint32_t>(exponent + 15);
        if (mantissa == (1u << mantissaBits)) { // rounded up into the next exponent
            mantissa = 0;
            ++biased;
        }
        if (biased > 30) return maxEncoded;
        return (biased << mantissaBits) | mantissa;
    }

    inline float UnpackUFloat(const uint32_t encoded, const uint32_t mantissaBits) {
        const uint32_t exponent = encoded >> mantissaBits;
        const uint32_t mantissa = encoded & ((1u << mantissaBits) - 1u);
        const float    m        = static_cast<float>(mantissa) / static_cast<float>(1u << mantissaBits);
        if (exponent == 0) return std::ldexp(m, -14);
        return std::ldexp(1.f + m, static_cast<int>(exponent) - 15);
    }
} // namespace nox_env_detail

/// The largest value R11G11B10_FLOAT can hold (red and green; blue's is 64512).
constexpr float NOX_ENV_MAX_VALUE = 65024.f;

/// Packs linear RGB into one R11G11B10_FLOAT texel (R in the low bits).
///
/// Negative and NaN channels become 0; values above the format's range clamp.
/// @param rgb Linear RGB.
/// @return The packed texel.
inline uint32_t NoxEnvPack(const float rgb[3]) {
    return nox_env_detail::PackUFloat(rgb[0], 6) | (nox_env_detail::PackUFloat(rgb[1], 6) << 11) |
           (nox_env_detail::PackUFloat(rgb[2], 5) << 22);
}

/// Unpacks one R11G11B10_FLOAT texel; the inverse of NoxEnvPack.
/// @param texel    The packed texel.
/// @param[out] rgb Linear RGB.
inline void NoxEnvUnpack(const uint32_t texel, float rgb[3]) {
    rgb[0] = nox_env_detail::UnpackUFloat(texel & 0x7FF, 6);
    rgb[1] = nox_env_detail::UnpackUFloat((texel >> 11) & 0x7FF, 6);
    rgb[2] = nox_env_detail::UnpackUFloat(texel >> 22, 5);
}