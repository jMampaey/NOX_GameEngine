#include "debug_text.hpp"

#include <cmath>
#include <cstdio>

// stb_truetype lives only in this file: static functions, so it can't clash
// with another copy in any module or in engine.tests
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <stb_truetype.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace nox::debugtext {

    namespace {
        constexpr size_t kMaxFontFileSize = 16u * 1024u * 1024u;

        // Tried smallest first; the first that holds every glyph is used
        constexpr uint32_t kAtlasSizes[][2] = {
            {128, 64}, {128, 128}, {256, 128}, {256, 256}, {512, 256}, {512, 512}, {1024, 512}, {1024, 1024},
        };

        char Printable(const char c) {
            return c >= kFirstChar && c <= kLastChar ? c : kFallbackChar;
        }

        uint32_t TextLength(const char* text) {
            if (!text) return 0;
            uint32_t length = 0;
            while (length < kMaxTextLength && text[length] != '\0') ++length;
            return length;
        }
    }

    bool LoadFontFile(const char* path, std::vector<uint8_t>& out) {
        if (!path || path[0] == '\0') return false;

        FILE* f = nullptr;
#ifdef _MSC_VER
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
#else
        f = std::fopen(path, "rb");
        if (!f) return false;
#endif
        bool                 ok = false;
        std::vector<uint8_t> bytes;
        if (std::fseek(f, 0, SEEK_END) == 0) {
            const long size = std::ftell(f);
            if (size > 0 && static_cast<size_t>(size) <= kMaxFontFileSize && std::fseek(f, 0, SEEK_SET) == 0) {
                bytes.resize(static_cast<size_t>(size));
                ok = std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
            }
        }
        std::fclose(f);

        if (ok) out = std::move(bytes);
        return ok;
    }

    bool BakeDebugFont(const uint8_t* ttf, const size_t ttfSize, const float pixelSize, DebugFont& font,
                       DebugAtlas& atlas) {
        font  = {};
        atlas = {};
        if (!ttf || ttfSize < 12 || !(pixelSize >= kMinPixelSize && pixelSize <= kMaxPixelSize)) return false;

        // stb reads the tables without bounds checks: only hand it something
        // that at least parses as a font
        const int offset = stbtt_GetFontOffsetForIndex(ttf, 0);
        if (offset < 0) return false;
        stbtt_fontinfo info;
        if (!stbtt_InitFont(&info, ttf, offset)) return false;

        stbtt_bakedchar baked[kGlyphCount];
        DebugAtlas      result;
        bool            fits = false;
        for (const auto& size : kAtlasSizes) {
            result.width  = size[0];
            result.height = size[1];
            result.pixels.assign(static_cast<size_t>(result.width) * result.height, 0);
            // > 0: the first unused row, so everything fit
            if (stbtt_BakeFontBitmap(ttf, offset, pixelSize, result.pixels.data(), static_cast<int>(result.width),
                                     static_cast<int>(result.height), kFirstChar, static_cast<int>(kGlyphCount),
                                     baked) > 0) {
                fits = true;
                break;
            }
        }
        if (!fits) return false;

        int ascent = 0, descent = 0, lineGap = 0;
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
        const float scale = stbtt_ScaleForPixelHeight(&info, pixelSize);

        DebugFont out;
        out.pixelSize  = pixelSize;
        out.ascent     = static_cast<float>(ascent) * scale;
        out.descent    = static_cast<float>(descent) * scale;
        out.lineHeight = static_cast<float>(ascent - descent + lineGap) * scale;

        const float invW = 1.0f / static_cast<float>(result.width);
        const float invH = 1.0f / static_cast<float>(result.height);
        for (uint32_t i = 0; i < kGlyphCount; ++i) {
            const stbtt_bakedchar& b = baked[i];
            DebugGlyph&            g = out.glyphs[i];
            g.u0      = static_cast<float>(b.x0) * invW;
            g.v0      = static_cast<float>(b.y0) * invH;
            g.u1      = static_cast<float>(b.x1) * invW;
            g.v1      = static_cast<float>(b.y1) * invH;
            g.xOffset = b.xoff;
            g.yOffset = b.yoff;
            g.width   = static_cast<float>(b.x1 - b.x0);
            g.height  = static_cast<float>(b.y1 - b.y0);
            g.advance = b.xadvance;
        }

        font  = out;
        atlas = std::move(result);
        return true;
    }

    uint32_t CountDebugGlyphs(const char* text) {
        const uint32_t length = TextLength(text);
        uint32_t       count  = 0;
        for (uint32_t i = 0; i < length; ++i)
            if (Printable(text[i]) != ' ') ++count;
        return count;
    }

    uint32_t LayoutDebugText(const DebugFont& font, const char* text, DebugGlyphQuad* out, const uint32_t maxQuads,
                             const TextAlign align) {
        if (!font.IsValid() || !out) return 0;
        const uint32_t length = TextLength(text);
        const uint32_t count  = CountDebugGlyphs(text);
        if (count == 0 || count > maxQuads) return 0;

        float width = 0;
        for (uint32_t i = 0; i < length; ++i) width += font.Glyph(Printable(text[i])).advance;

        // Whole pixels: the start of the pen and the baseline, so every quad
        // lands on the pixel grid
        const bool  centred  = align == TextAlign::Center;
        const float startX   = centred ? std::floor(-width * 0.5f + 0.5f) : 0.f;
        const float boxTop   = centred ? -(font.ascent - font.descent) * 0.5f : 0.f;
        const float baseline = std::floor(boxTop + font.ascent + 0.5f);

        uint32_t written = 0;
        float    pen     = startX;
        for (uint32_t i = 0; i < length; ++i) {
            const char        c = Printable(text[i]);
            const DebugGlyph& g = font.Glyph(c);
            if (c != ' ') {
                DebugGlyphQuad& q = out[written++];
                q.x0 = std::floor(pen + g.xOffset + 0.5f);
                q.y0 = std::floor(baseline + g.yOffset + 0.5f);
                q.x1 = q.x0 + g.width;
                q.y1 = q.y0 + g.height;
                q.u0 = g.u0;
                q.v0 = g.v0;
                q.u1 = g.u1;
                q.v1 = g.v1;
            }
            pen += g.advance;
        }
        return written;
    }

} // namespace nox::debugtext