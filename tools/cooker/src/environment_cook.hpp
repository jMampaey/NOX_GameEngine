#pragma once

#include "asset_id.hpp"
#include "asset_meta.hpp"
#include "nox_env.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Environment cook (HDR environment maps and sky, step 1) ────────────────
//
// .hdr (equirectangular) -> .noxenv: the prefiltered specular cubemap and the
// SH9 irradiance (format in nox_env.hpp). Everything runs on the CPU, in the
// cooker: deterministic, testable, and the runtime only loads the result.
//
//   LoadHdr          the source, as linear float RGB (stb_image)
//   EquirectToCube   mip 0: the image resampled onto the six faces
//   BuildBoxChain    a plain 2x2-average mip chain of mip 0: what the
//                    prefilter reads from (filtered importance sampling)
//   Prefilter        one mip per roughness step, GGX importance sampled
//   ProjectIrradiance SH9 of the image, convolved with the cosine lobe
//   WriteNoxEnv      the file
//
// The pieces are public so the tests can check each one on small inputs.
// Every function is thread-safe (no shared state); Prefilter and
// EquirectToCube use every core.

namespace EnvironmentCook {

    /// Import settings for one environment (from its .meta; defaults otherwise).
    struct Settings {
        uint32_t faceSize         = 512;   ///< Mip 0 of each face; a power of two.
        uint32_t sampleCount      = 256;   ///< GGX samples per texel when prefiltering.
        float    clampRadiance    = 0.f;   ///< > 0: brightest channel capped at this (tames the sun); 0 = off.
        bool     softenIrradiance = true;  ///< Scale SH bands 1 and 2 down so a strong sun doesn't ring.

        [[nodiscard]] static Settings FromMeta(const AssetMeta& meta);
    };

    /// A float RGB image, rows top to bottom.
    struct Image {
        uint32_t           width  = 0;
        uint32_t           height = 0;
        std::vector<float> rgb; ///< width * height * 3 floats.
    };

    /// One mip of a cube: six square faces of float RGB, rows top to bottom.
    struct CubeMip {
        uint32_t           size = 0;
        std::vector<float> faces[NOX_ENV_FACE_COUNT]; ///< size * size * 3 floats each.
    };

    /// A cube's mips, largest first.
    using CubeChain = std::vector<CubeMip>;

    /// Loads an .hdr as linear RGB. Refused (with *error) when it can't be
    /// read or isn't exactly 2:1 (equirectangular).
    bool LoadHdr(const char* path, Image* out, std::string* error);

    /// Caps every pixel's brightest channel at maxValue, keeping its hue. maxValue <= 0: no change.
    void ClampRadiance(Image& image, float maxValue);

    /// The image resampled onto the six faces (bilinear, supersampled when
    /// the image has more pixels per face than the cube).
    CubeMip EquirectToCube(const Image& image, uint32_t faceSize);

    /// mip 0 and its 2x2 averages down to 1x1.
    CubeChain BuildBoxChain(const CubeMip& base);

    /// Bilinear within a face, linear between mips. lod is clamped to the chain.
    void SampleCube(const CubeChain& chain, const float direction[3], float lod, float rgb[3]);

    /// The prefiltered cube: mip 0 is source[0] as it is, mip m > 0 is the
    /// GGX lobe of roughness m / (mipCount - 1) (N = V = R), with mipCount
    /// mips sized from source[0].size. source is a BuildBoxChain chain.
    CubeChain Prefilter(const CubeChain& source, uint32_t mipCount, uint32_t sampleCount);

    /// SH9 of the cube's radiance, convolved with the cosine lobe and divided
    /// by π (nox_env.hpp). soften scales bands 1 and 2 by 0.86 and 0.8, so a
    /// small bright light never gives negative irradiance (ringing).
    void ProjectIrradiance(const CubeChain& source, bool soften, float sh[NOX_ENV_SH_FLOATS]);

    /// Writes a .noxenv atomically from a prefiltered chain.
    bool WriteNoxEnv(const char* dst, AssetID id, const CubeChain& prefiltered, const float sh[NOX_ENV_SH_FLOATS]);

    /// Reads a whole .noxenv. False for a missing file, a bad header (or one
    /// for another asset, when expected is valid) or a wrong size.
    bool ReadNoxEnv(const char* path, AssetID expected, NoxEnvHeader* header, std::vector<uint32_t>* texels);

} // namespace EnvironmentCook

// Cook one .hdr to a .noxenv. The import settings come from "<src>.meta";
// without a readable environment meta the defaults are used.
bool CookEnvironment(const char* src, AssetID id, const char* dst);

// Same, with the settings given explicitly.
bool CookEnvironment(const char* src, AssetID id, const char* dst, const EnvironmentCook::Settings& settings);