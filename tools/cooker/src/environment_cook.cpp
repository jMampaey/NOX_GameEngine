#include "environment_cook.hpp"
#include "file_utils.hpp"
#include "log.hpp"

#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

namespace EnvironmentCook {

    namespace {
        constexpr float kPi = 3.14159265358979323846f;

        // softenIrradiance: per-band scale (bands 0, 1, 2). SH9 of a small,
        // bright light rings: about 120 degrees away from it the irradiance
        // goes negative and that side turns darker than its surroundings.
        // These are about the gentlest weights that keep a single point
        // light's irradiance non-negative in every direction (with band 2 at
        // w2, band 1 may be at most sqrt(1.875 w2 - 1.17 w2^2) = 0.866 at 0.8)
        constexpr double kShSoften[3] = {1.0, 0.86, 0.8};

        // Runs fn(i) for i in [0, count) on every core. Each index is
        // independent, so the result doesn't depend on scheduling
        template<typename Fn>
        void ParallelFor(const uint32_t count, Fn&& fn) {
            if (count == 0) return;
            const uint32_t cores   = std::max(1u, std::thread::hardware_concurrency());
            const uint32_t threads = std::min(count, cores);
            std::atomic<uint32_t> next{0};
            auto worker = [&] {
                for (uint32_t i = next.fetch_add(1); i < count; i = next.fetch_add(1)) fn(i);
            };
            std::vector<std::thread> pool;
            pool.reserve(threads - 1);
            for (uint32_t t = 1; t < threads; ++t) pool.emplace_back(worker);
            worker();
            for (std::thread& thread : pool) thread.join();
        }

        void Normalize(float d[3]) {
            const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (length > 0.f) {
                d[0] /= length;
                d[1] /= length;
                d[2] /= length;
            }
        }

        void Cross(const float a[3], const float b[3], float out[3]) {
            out[0] = a[1] * b[2] - a[2] * b[1];
            out[1] = a[2] * b[0] - a[0] * b[2];
            out[2] = a[0] * b[1] - a[1] * b[0];
        }

        // Bilinear, wrapping around horizontally, clamped at the poles
        void SampleEquirect(const Image& image, const float u, const float v, float rgb[3]) {
            const auto  w  = static_cast<int32_t>(image.width);
            const auto  h  = static_cast<int32_t>(image.height);
            const float x  = u * static_cast<float>(w) - 0.5f;
            const float y  = v * static_cast<float>(h) - 0.5f;
            const float fx = std::floor(x), fy = std::floor(y);
            const float tx = x - fx, ty = y - fy;

            auto wrapX  = [w](const int32_t i) { return ((i % w) + w) % w; };
            auto clampY = [h](const int32_t i) { return std::clamp(i, 0, h - 1); };
            const int32_t x0 = wrapX(static_cast<int32_t>(fx)), x1 = wrapX(static_cast<int32_t>(fx) + 1);
            const int32_t y0 = clampY(static_cast<int32_t>(fy)), y1 = clampY(static_cast<int32_t>(fy) + 1);

            auto at = [&](const int32_t px, const int32_t py, const int c) {
                return image.rgb[(static_cast<size_t>(py) * w + px) * 3 + c];
            };
            for (int c = 0; c < 3; ++c) {
                const float top    = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * tx;
                const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * tx;
                rgb[c]             = top + (bottom - top) * ty;
            }
        }

        // Bilinear within one face, clamped at its edges
        void SampleFace(const CubeMip& mip, const uint32_t face, const float s, const float t, float rgb[3]) {
            const auto  size = static_cast<int32_t>(mip.size);
            const float x    = (s * 0.5f + 0.5f) * static_cast<float>(size) - 0.5f;
            const float y    = (t * 0.5f + 0.5f) * static_cast<float>(size) - 0.5f;
            const float fx   = std::floor(x), fy = std::floor(y);
            const float tx   = x - fx, ty = y - fy;

            auto clampI = [size](const int32_t i) { return std::clamp(i, 0, size - 1); };
            const int32_t x0 = clampI(static_cast<int32_t>(fx)), x1 = clampI(static_cast<int32_t>(fx) + 1);
            const int32_t y0 = clampI(static_cast<int32_t>(fy)), y1 = clampI(static_cast<int32_t>(fy) + 1);

            const std::vector<float>& p = mip.faces[face];
            auto at = [&](const int32_t px, const int32_t py, const int c) {
                return p[(static_cast<size_t>(py) * size + px) * 3 + c];
            };
            for (int c = 0; c < 3; ++c) {
                const float top    = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * tx;
                const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * tx;
                rgb[c]             = top + (bottom - top) * ty;
            }
        }

        // The centre of a texel as a face position (-1 to 1)
        float TexelCentre(const uint32_t index, const uint32_t size) {
            return (static_cast<float>(index) + 0.5f) / static_cast<float>(size) * 2.f - 1.f;
        }

        CubeMip EmptyMip(const uint32_t size) {
            CubeMip mip;
            mip.size = size;
            for (std::vector<float>& face : mip.faces) face.assign(static_cast<size_t>(size) * size * 3, 0.f);
            return mip;
        }

        float RadicalInverse(uint32_t bits) {
            bits = (bits << 16u) | (bits >> 16u);
            bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
            bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
            bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
            bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
            return static_cast<float>(bits) * 2.3283064365386963e-10f; // / 2^32
        }

        // One GGX sample in tangent space (N = +Z), with N = V = R: the light
        // direction, its N.L weight and the source mip to read it from
        struct LobeSample {
            float l[3]  = {};
            float nDotL = 0.f;
            float lod   = 0.f;
        };

        std::vector<LobeSample> LobeSamples(const float roughness, const uint32_t sampleCount, const uint32_t sourceSize,
                                            const uint32_t sourceMips) {
            const float alpha  = roughness * roughness;
            const float alpha2 = alpha * alpha;
            // Solid angle of one texel of the source's mip 0 (cube distortion ignored)
            const float texelSolidAngle = 4.f * kPi / (6.f * static_cast<float>(sourceSize) * static_cast<float>(sourceSize));
            const float maxLod          = static_cast<float>(sourceMips - 1);

            std::vector<LobeSample> samples;
            samples.reserve(sampleCount);
            for (uint32_t i = 0; i < sampleCount; ++i) {
                const float u1 = (static_cast<float>(i) + 0.5f) / static_cast<float>(sampleCount);
                const float u2 = RadicalInverse(i);

                // GGX-distributed half vector
                const float phi      = 2.f * kPi * u1;
                const float cosTheta = std::sqrt((1.f - u2) / (1.f + (alpha2 - 1.f) * u2));
                const float sinTheta = std::sqrt(std::max(0.f, 1.f - cosTheta * cosTheta));
                const float h[3]     = {sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta};

                // L = reflect(-V, H) with V = N = +Z
                const float nDotH = cosTheta;
                const float nDotL = 2.f * nDotH * nDotH - 1.f;
                if (nDotL <= 0.f) continue;

                // Filtered importance sampling: read from the mip whose texels
                // cover about as much solid angle as this sample stands for
                const float d = alpha2 / (kPi * std::pow(nDotH * nDotH * (alpha2 - 1.f) + 1.f, 2.f));
                const float pdf               = d * 0.25f; // D * NdotH / (4 VdotH), VdotH = NdotH
                const float sampleSolidAngle  = 1.f / (static_cast<float>(sampleCount) * pdf + 1e-6f);
                const float lod = std::clamp(0.5f * std::log2(sampleSolidAngle / texelSolidAngle) + 1.f, 0.f, maxLod);

                LobeSample sample;
                sample.l[0]  = 2.f * nDotH * h[0];
                sample.l[1]  = 2.f * nDotH * h[1];
                sample.l[2]  = 2.f * nDotH * h[2] - 1.f;
                sample.nDotL = nDotL;
                sample.lod   = lod;
                samples.push_back(sample);
            }
            return samples;
        }
    } // namespace

    Settings Settings::FromMeta(const AssetMeta& meta) {
        Settings settings;
        settings.faceSize         = meta.envFaceSize;
        settings.sampleCount      = meta.envSampleCount;
        settings.clampRadiance    = meta.envClampRadiance;
        settings.softenIrradiance = meta.envSoftenIrradiance;
        return settings;
    }

    bool LoadHdr(const char* path, Image* out, std::string* error) {
        auto fail = [error](std::string message) {
            if (error) *error = std::move(message);
            return false;
        };
        if (!path || !out) return fail("no path");

        int    width = 0, height = 0, channels = 0;
        float* pixels = stbi_loadf(path, &width, &height, &channels, 3);
        if (!pixels) return fail(std::string("cannot read the image: ") + stbi_failure_reason());

        if (width <= 0 || height <= 0 || width != 2 * height) {
            stbi_image_free(pixels);
            return fail("is " + std::to_string(width) + "x" + std::to_string(height) +
                        "; an environment must be equirectangular (exactly 2:1)");
        }

        out->width  = static_cast<uint32_t>(width);
        out->height = static_cast<uint32_t>(height);
        out->rgb.assign(pixels, pixels + static_cast<size_t>(width) * height * 3);
        stbi_image_free(pixels);
        return true;
    }

    void ClampRadiance(Image& image, const float maxValue) {
        if (!(maxValue > 0.f)) return;
        for (size_t i = 0; i + 2 < image.rgb.size(); i += 3) {
            float*      p      = &image.rgb[i];
            const float bright = std::max({p[0], p[1], p[2]});
            if (bright > maxValue) {
                const float scale = maxValue / bright;
                p[0] *= scale;
                p[1] *= scale;
                p[2] *= scale;
            }
        }
    }

    CubeMip EquirectToCube(const Image& image, const uint32_t faceSize) {
        CubeMip cube = EmptyMip(faceSize);
        if (faceSize == 0 || image.width == 0 || image.height == 0) return cube;

        // About width / 4 source pixels span one face: supersample when that
        // is more than the face has, so a large image doesn't alias
        const uint32_t perAxis =
            std::clamp((image.width + 4 * faceSize - 1) / (4 * faceSize), 1u, 4u);
        const float weight = 1.f / static_cast<float>(perAxis * perAxis);

        ParallelFor(NOX_ENV_FACE_COUNT * faceSize, [&](const uint32_t job) {
            const uint32_t face = job / faceSize;
            const uint32_t y    = job % faceSize;
            float*         row  = cube.faces[face].data() + static_cast<size_t>(y) * faceSize * 3;
            for (uint32_t x = 0; x < faceSize; ++x) {
                float sum[3] = {};
                for (uint32_t sy = 0; sy < perAxis; ++sy) {
                    for (uint32_t sx = 0; sx < perAxis; ++sx) {
                        const float s = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(perAxis)) /
                                            static_cast<float>(faceSize) * 2.f - 1.f;
                        const float t = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(perAxis)) /
                                            static_cast<float>(faceSize) * 2.f - 1.f;
                        float d[3];
                        NoxEnvFaceDirection(face, s, t, d);
                        Normalize(d);
                        float u, v, rgb[3];
                        NoxEnvEquirectUv(d, &u, &v);
                        SampleEquirect(image, u, v, rgb);
                        for (int c = 0; c < 3; ++c) sum[c] += rgb[c];
                    }
                }
                for (int c = 0; c < 3; ++c) row[x * 3 + c] = sum[c] * weight;
            }
        });
        return cube;
    }

    CubeChain BuildBoxChain(const CubeMip& base) {
        CubeChain chain;
        chain.push_back(base);
        while (chain.back().size > 1) {
            const CubeMip& above = chain.back();
            const uint32_t size  = above.size / 2;
            CubeMip        mip   = EmptyMip(size);
            for (uint32_t face = 0; face < NOX_ENV_FACE_COUNT; ++face) {
                const std::vector<float>& src = above.faces[face];
                std::vector<float>&       dst = mip.faces[face];
                for (uint32_t y = 0; y < size; ++y)
                    for (uint32_t x = 0; x < size; ++x)
                        for (int c = 0; c < 3; ++c) {
                            auto at = [&](const uint32_t px, const uint32_t py) {
                                return src[(static_cast<size_t>(py) * above.size + px) * 3 + c];
                            };
                            dst[(static_cast<size_t>(y) * size + x) * 3 + c] =
                                0.25f * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) +
                                         at(2 * x + 1, 2 * y + 1));
                        }
            }
            chain.push_back(std::move(mip));
        }
        return chain;
    }

    void SampleCube(const CubeChain& chain, const float direction[3], const float lod, float rgb[3]) {
        rgb[0] = rgb[1] = rgb[2] = 0.f;
        if (chain.empty()) return;

        uint32_t face;
        float    s, t;
        NoxEnvFaceFromDirection(direction, &face, &s, &t);

        const float    l  = std::clamp(lod, 0.f, static_cast<float>(chain.size() - 1));
        const auto     l0 = static_cast<uint32_t>(l);
        const uint32_t l1 = std::min(l0 + 1, static_cast<uint32_t>(chain.size() - 1));
        const float    f  = l - static_cast<float>(l0);

        SampleFace(chain[l0], face, s, t, rgb);
        if (f > 0.f && l1 != l0) {
            float upper[3];
            SampleFace(chain[l1], face, s, t, upper);
            for (int c = 0; c < 3; ++c) rgb[c] += (upper[c] - rgb[c]) * f;
        }
    }

    CubeChain Prefilter(const CubeChain& source, const uint32_t mipCount, const uint32_t sampleCount) {
        CubeChain out;
        if (source.empty() || mipCount == 0) return out;
        const uint32_t baseSize = source[0].size;

        out.push_back(source[0]); // roughness 0: the image itself (and the sky)
        for (uint32_t mip = 1; mip < mipCount; ++mip) {
            const uint32_t size      = NoxEnvMipSize(baseSize, mip);
            const float    roughness = static_cast<float>(mip) / static_cast<float>(mipCount - 1);
            const std::vector<LobeSample> samples =
                LobeSamples(roughness, std::max(1u, sampleCount), baseSize, static_cast<uint32_t>(source.size()));

            CubeMip result = EmptyMip(size);
            ParallelFor(NOX_ENV_FACE_COUNT * size, [&](const uint32_t job) {
                const uint32_t face = job / size;
                const uint32_t y    = job % size;
                float*         row  = result.faces[face].data() + static_cast<size_t>(y) * size * 3;
                for (uint32_t x = 0; x < size; ++x) {
                    float n[3];
                    NoxEnvFaceDirection(face, TexelCentre(x, size), TexelCentre(y, size), n);
                    Normalize(n);

                    // Tangent frame around N
                    const float up[3] = {0.f, std::fabs(n[1]) < 0.999f ? 1.f : 0.f, std::fabs(n[1]) < 0.999f ? 0.f : 1.f};
                    float       tangent[3], bitangent[3];
                    Cross(up, n, tangent);
                    Normalize(tangent);
                    Cross(n, tangent, bitangent);

                    float sum[3] = {}, total = 0.f;
                    for (const LobeSample& sample : samples) {
                        float l[3];
                        for (int c = 0; c < 3; ++c)
                            l[c] = tangent[c] * sample.l[0] + bitangent[c] * sample.l[1] + n[c] * sample.l[2];
                        float rgb[3];
                        SampleCube(source, l, sample.lod, rgb);
                        for (int c = 0; c < 3; ++c) sum[c] += rgb[c] * sample.nDotL;
                        total += sample.nDotL;
                    }
                    for (int c = 0; c < 3; ++c) row[x * 3 + c] = total > 0.f ? sum[c] / total : 0.f;
                }
            });
            out.push_back(std::move(result));
        }
        return out;
    }

    void ProjectIrradiance(const CubeChain& source, const bool soften, float sh[NOX_ENV_SH_FLOATS]) {
        std::fill(sh, sh + NOX_ENV_SH_FLOATS, 0.f);
        if (source.empty()) return;

        // Low frequencies only: a small mip holds everything SH9 can see
        const CubeMip* level = &source.back();
        for (const CubeMip& mip : source)
            if (mip.size <= 64) {
                level = &mip;
                break;
            }

        double coefficients[NOX_ENV_SH_FLOATS] = {};
        double totalWeight                     = 0.0;
        const uint32_t size                    = level->size;
        const double   texelArea               = 4.0 / (static_cast<double>(size) * size); // in face units

        for (uint32_t face = 0; face < NOX_ENV_FACE_COUNT; ++face) {
            for (uint32_t y = 0; y < size; ++y) {
                for (uint32_t x = 0; x < size; ++x) {
                    const float s = TexelCentre(x, size), t = TexelCentre(y, size);
                    float       d[3];
                    NoxEnvFaceDirection(face, s, t, d);
                    Normalize(d);
                    const double solidAngle = texelArea / std::pow(1.0 + s * s + t * t, 1.5);

                    float basis[9];
                    NoxEnvShBasis(d, basis);
                    const float* rgb = &level->faces[face][(static_cast<size_t>(y) * size + x) * 3];
                    for (uint32_t i = 0; i < 9; ++i)
                        for (uint32_t c = 0; c < 3; ++c) coefficients[i * 3 + c] += rgb[c] * basis[i] * solidAngle;
                    totalWeight += solidAngle;
                }
            }
        }

        // The texel solid angles are an approximation: rescale so they cover
        // exactly the sphere (a uniform environment must come out exact)
        const double normalise = totalWeight > 0.0 ? 4.0 * kPi / totalWeight : 0.0;

        // Cosine-lobe convolution divided by pi (Ramamoorthi & Hanrahan):
        // A_l / pi = 1, 2/3, 1/4
        constexpr double kBand[9]   = {1.0, 2.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0, 0.25, 0.25, 0.25, 0.25, 0.25};
        constexpr int    kBandOf[9] = {0, 1, 1, 1, 2, 2, 2, 2, 2};
        for (uint32_t i = 0; i < 9; ++i) {
            double scale = kBand[i] * normalise;
            if (soften) scale *= kShSoften[kBandOf[i]];
            for (uint32_t c = 0; c < 3; ++c) sh[i * 3 + c] = static_cast<float>(coefficients[i * 3 + c] * scale);
        }
    }

    bool WriteNoxEnv(const char* dst, const AssetID id, const CubeChain& prefiltered,
                     const float sh[NOX_ENV_SH_FLOATS]) {
        if (!dst || prefiltered.empty() || !sh) return false;
        const uint32_t faceSize = prefiltered[0].size;
        const uint32_t mipCount = NoxEnvMipCount(faceSize);
        if (!NoxEnvIsValidFaceSize(faceSize) || prefiltered.size() != mipCount) return false;
        for (uint32_t mip = 0; mip < mipCount; ++mip) {
            const uint32_t size = NoxEnvMipSize(faceSize, mip);
            if (prefiltered[mip].size != size) return false;
            for (const std::vector<float>& face : prefiltered[mip].faces)
                if (face.size() != static_cast<size_t>(size) * size * 3) return false;
        }

        NoxEnvHeader header{};
        header.magic    = NOX_ENV_MAGIC;
        header.version  = NOX_ENV_VERSION;
        header.id       = id;
        header.faceSize = faceSize;
        header.mipCount = mipCount;
        header.format   = NOX_ENV_FORMAT_R11G11B10F;
        std::copy(sh, sh + NOX_ENV_SH_FLOATS, header.irradianceSh);

        std::vector<uint8_t> bytes(sizeof(header) + NoxEnvDataBytes(faceSize, mipCount));
        std::memcpy(bytes.data(), &header, sizeof(header));
        auto* texels = reinterpret_cast<uint32_t*>(bytes.data() + sizeof(header));

        // Face-major: face 0's mips, then face 1's, ... (D3D12 subresource order)
        size_t next = 0;
        for (uint32_t face = 0; face < NOX_ENV_FACE_COUNT; ++face)
            for (uint32_t mip = 0; mip < mipCount; ++mip) {
                const std::vector<float>& rgb = prefiltered[mip].faces[face];
                for (size_t i = 0; i < rgb.size(); i += 3) texels[next++] = NoxEnvPack(&rgb[i]);
            }

        return WriteFileAtomic(dst, bytes.data(), bytes.size());
    }

    bool ReadNoxEnv(const char* path, const AssetID expected, NoxEnvHeader* header, std::vector<uint32_t>* texels) {
        if (!path || !header) return false;
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;

        bool ok = _fseeki64(f, 0, SEEK_END) == 0;
        const int64_t size = ok ? _ftelli64(f) : -1;
        ok = ok && size >= static_cast<int64_t>(sizeof(NoxEnvHeader)) && _fseeki64(f, 0, SEEK_SET) == 0;
        ok = ok && fread(header, sizeof(NoxEnvHeader), 1, f) == 1;
        ok = ok && NoxEnvIsValidHeader(*header, static_cast<uint64_t>(size));
        ok = ok && (!expected.IsValid() || header->id == expected);
        if (ok && texels) {
            texels->resize(NoxEnvDataBytes(header->faceSize, header->mipCount) / 4);
            ok = fread(texels->data(), 4, texels->size(), f) == texels->size();
        }
        fclose(f);
        return ok;
    }

} // namespace EnvironmentCook

// ── CookEnvironment ────────────────────────────────────────────────────────

bool CookEnvironment(const char* src, const AssetID id, const char* dst) {
    if (!src || !dst) return false;

    // Import settings from "<src>.meta"; without one (a test or a bare CLI
    // cook) the defaults. ResolveSourceMeta has already refused broken ones
    // for the UUID-based cooks
    AssetMeta meta;
    char      metaPath[1024];
    if (MakeMetaPath(metaPath, sizeof(metaPath), src) && ReadMeta(metaPath, &meta) == MetaReadResult::Ok &&
        meta.type == AssetType::Environment)
        return CookEnvironment(src, id, dst, EnvironmentCook::Settings::FromMeta(meta));
    return CookEnvironment(src, id, dst, EnvironmentCook::Settings{});
}

bool CookEnvironment(const char* src, const AssetID id, const char* dst, const EnvironmentCook::Settings& settings) {
    using namespace EnvironmentCook;
    if (!src || !dst) return false;

    if (!NoxEnvIsValidFaceSize(settings.faceSize) || settings.sampleCount == 0) {
        Log::Error("[cooker] '{}': face size {} / sample count {} is not allowed", src, settings.faceSize,
                   settings.sampleCount);
        return false;
    }

    const auto start = std::chrono::steady_clock::now();

    Image       image;
    std::string error;
    if (!LoadHdr(src, &image, &error)) {
        Log::Error("[cooker] '{}': {}", src, error);
        return false;
    }
    ClampRadiance(image, settings.clampRadiance);

    const CubeChain source   = BuildBoxChain(EquirectToCube(image, settings.faceSize));
    const uint32_t  mipCount = NoxEnvMipCount(settings.faceSize);
    const CubeChain filtered = Prefilter(source, mipCount, settings.sampleCount);

    float sh[NOX_ENV_SH_FLOATS];
    ProjectIrradiance(source, settings.softenIrradiance, sh);

    if (!WriteNoxEnv(dst, id, filtered, sh)) {
        Log::Error("[cooker] cannot write '{}'", dst);
        return false;
    }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    Log::Info("[cooker] {} -> {} ({}x{} source, {} faces, {} mips, {} samples, {} ms)", src, dst, image.width,
              image.height, settings.faceSize, mipCount, settings.sampleCount, ms.count());
    return true;
}