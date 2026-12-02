#include "texture_mips.hpp"
#include "nox_tex.hpp"

#include <cmath>
#include <cstring>

namespace TextureMips {

    namespace {
        // The 256 sRGB decodes, computed once
        struct SrgbTable {
            float values[256];
            SrgbTable() {
                for (int i = 0; i < 256; ++i) {
                    const float c = static_cast<float>(i) / 255.f;
                    values[i]     = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
                }
            }
        };

        const SrgbTable& Table() {
            static const SrgbTable table;
            return table;
        }

        uint8_t ToByte(const float value01) {
            const float clamped = value01 < 0.f ? 0.f : (value01 > 1.f ? 1.f : value01);
            return static_cast<uint8_t>(clamped * 255.f + 0.5f);
        }

        // [begin, end) of the source pixels destination pixel `i` covers
        void SourceRange(const uint32_t i, const uint32_t srcSize, const uint32_t dstSize, uint32_t* begin,
                         uint32_t* end) {
            *begin = static_cast<uint32_t>(static_cast<uint64_t>(i) * srcSize / dstSize);
            *end   = static_cast<uint32_t>((static_cast<uint64_t>(i + 1) * srcSize + dstSize - 1) / dstSize);
            if (*end <= *begin) *end = *begin + 1;
            if (*end > srcSize) *end = srcSize;
        }
    } // namespace

    float SrgbToLinear(const uint8_t value) { return Table().values[value]; }

    uint8_t LinearToSrgb(const float value) {
        const float c       = value < 0.f ? 0.f : (value > 1.f ? 1.f : value);
        const float encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
        return ToByte(encoded);
    }

    void FlipGreen(uint8_t* rgba, const uint64_t pixelCount) {
        if (!rgba) return;
        for (uint64_t i = 0; i < pixelCount; ++i) rgba[i * 4 + 1] = static_cast<uint8_t>(255 - rgba[i * 4 + 1]);
    }

    void Downsample(const uint8_t* src, const uint32_t srcWidth, const uint32_t srcHeight, uint8_t* dst,
                    const uint32_t dstWidth, const uint32_t dstHeight, const TextureUsage usage) {
        if (!src || !dst || srcWidth == 0 || srcHeight == 0 || dstWidth == 0 || dstHeight == 0) return;

        for (uint32_t y = 0; y < dstHeight; ++y) {
            uint32_t y0, y1;
            SourceRange(y, srcHeight, dstHeight, &y0, &y1);

            for (uint32_t x = 0; x < dstWidth; ++x) {
                uint32_t x0, x1;
                SourceRange(x, srcWidth, dstWidth, &x0, &x1);

                double sum[4] = {0, 0, 0, 0};
                for (uint32_t sy = y0; sy < y1; ++sy) {
                    for (uint32_t sx = x0; sx < x1; ++sx) {
                        const uint8_t* p = src + (static_cast<uint64_t>(sy) * srcWidth + sx) * 4;
                        switch (usage) {
                            case TextureUsage::Color:
                                for (int c = 0; c < 3; ++c) sum[c] += SrgbToLinear(p[c]);
                                break;
                            case TextureUsage::Normal:
                                for (int c = 0; c < 3; ++c) sum[c] += p[c] / 255.0 * 2.0 - 1.0;
                                break;
                            case TextureUsage::Data:
                                for (int c = 0; c < 3; ++c) sum[c] += p[c] / 255.0;
                                break;
                        }
                        sum[3] += p[3] / 255.0;
                    }
                }

                const double count = static_cast<double>(x1 - x0) * (y1 - y0);
                uint8_t*     out   = dst + (static_cast<uint64_t>(y) * dstWidth + x) * 4;

                switch (usage) {
                    case TextureUsage::Color:
                        for (int c = 0; c < 3; ++c) out[c] = LinearToSrgb(static_cast<float>(sum[c] / count));
                        break;
                    case TextureUsage::Normal: {
                        double n[3]      = {sum[0] / count, sum[1] / count, sum[2] / count};
                        const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                        // Opposing normals cancelled out: face straight out.
                        // The threshold is above byte noise (128 decodes to
                        // 0.004, not 0), so "+X and -X" doesn't pick a
                        // direction from the rounding error
                        if (len < 0.01) {
                            n[0] = 0;
                            n[1] = 0;
                            n[2] = 1;
                        } else {
                            for (double& v : n) v /= len;
                        }
                        for (int c = 0; c < 3; ++c) out[c] = ToByte(static_cast<float>(n[c] * 0.5 + 0.5));
                        break;
                    }
                    case TextureUsage::Data:
                        for (int c = 0; c < 3; ++c) out[c] = ToByte(static_cast<float>(sum[c] / count));
                        break;
                }
                out[3] = ToByte(static_cast<float>(sum[3] / count));
            }
        }
    }

    std::vector<uint8_t> BuildChain(const uint8_t* rgba, const uint32_t width, const uint32_t height,
                                    const TextureUsage usage, const bool flipGreen, uint32_t* outMipCount) {
        if (outMipCount) *outMipCount = 0;
        if (!rgba || width == 0 || height == 0) return {};

        const uint32_t mipCount = NoxTexFullMipCount(width, height);
        std::vector<uint8_t> chain(static_cast<size_t>(NoxTexDataBytes(width, height, mipCount)));

        const uint64_t baseBytes = static_cast<uint64_t>(width) * height * 4;
        memcpy(chain.data(), rgba, static_cast<size_t>(baseBytes));
        if (flipGreen) FlipGreen(chain.data(), static_cast<uint64_t>(width) * height);

        uint64_t srcOffset = 0;
        uint64_t dstOffset = baseBytes;
        for (uint32_t level = 1; level < mipCount; ++level) {
            const uint32_t sw = NoxTexMipWidth(width, level - 1), sh = NoxTexMipHeight(height, level - 1);
            const uint32_t dw = NoxTexMipWidth(width, level), dh = NoxTexMipHeight(height, level);
            Downsample(chain.data() + srcOffset, sw, sh, chain.data() + dstOffset, dw, dh, usage);
            srcOffset = dstOffset;
            dstOffset += static_cast<uint64_t>(dw) * dh * 4;
        }

        if (outMipCount) *outMipCount = mipCount;
        return chain;
    }

} // namespace TextureMips