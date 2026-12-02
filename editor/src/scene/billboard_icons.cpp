#include "billboard_icons.hpp"
#include "component_registry.hpp"
#include "editor_icons.hpp"
#include "i_renderer.hpp"
#include "log.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

// stb_truetype, private to this file: ImGui and the renderer's debug text
// each have their own copy, so the implementation is static here
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)   // third-party code; static, so its unused functions would warn (C4505)
#pragma warning(disable : 4505)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <stb_truetype.h>
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h> // GetModuleFileNameW: editor resources sit next to the exe
#endif

namespace nox::editor {

    namespace {
        constexpr uint32_t kCellBorder = 1; // empty pixels around each cell

        bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out) {
            // The path is UTF-8 (EditorIconFontPath): read it as such, not in the ANSI code page
            const std::u8string utf8(path.begin(), path.end());
            std::ifstream       file(std::filesystem::path(utf8), std::ios::binary);
            if (!file) return false;
            out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            return !out.empty() && out.size() <= 16u * 1024u * 1024u;
        }
    }

    float ClampIconCellPixels(const float cellPixels) {
        if (!(cellPixels >= kMinIconCellPixels)) return kMinIconCellPixels; // NaN too
        if (cellPixels > kMaxIconCellPixels) return kMaxIconCellPixels;
        return std::floor(cellPixels + 0.5f);
    }

    std::vector<uint32_t> BillboardCodepoints(const ComponentRegistry& registry) {
        std::vector<uint32_t> codepoints;
        codepoints.push_back(EditorIcons::CodepointOf(EditorIcons::Entity));
        for (uint32_t i = 0; i < registry.Count(); ++i)
            codepoints.push_back(EditorIcons::CodepointOf(EditorIcons::ForComponent(registry.At(i))));
        std::sort(codepoints.begin(), codepoints.end());
        codepoints.erase(std::unique(codepoints.begin(), codepoints.end()), codepoints.end());
        return codepoints;
    }

    bool BakeIconAtlas(const uint8_t* ttf, const size_t ttfSize, const float cellPixels,
                       const std::vector<uint32_t>& codepoints, IconAtlasImage& image,
                       std::vector<IconAtlasCell>& cells) {
        image = {};
        cells.clear();
        if (!ttf || ttfSize == 0 || codepoints.empty()) return false;

        stbtt_fontinfo font;
        const int      offset = stbtt_GetFontOffsetForIndex(ttf, 0);
        if (offset < 0 || !stbtt_InitFont(&font, ttf, offset)) return false;

        // The codepoints the font really has, sorted and unique
        std::vector<uint32_t> wanted = codepoints;
        std::sort(wanted.begin(), wanted.end());
        wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
        wanted.erase(std::remove_if(wanted.begin(), wanted.end(),
                                    [&](const uint32_t c) {
                                        return c == 0 || stbtt_FindGlyphIndex(&font, static_cast<int>(c)) == 0;
                                    }),
                     wanted.end());
        if (wanted.empty()) return false;

        // Square-ish grid
        const auto cell    = static_cast<uint32_t>(ClampIconCellPixels(cellPixels));
        const uint32_t stride  = cell + 2 * kCellBorder;
        const auto count   = static_cast<uint32_t>(wanted.size());
        const auto columns = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count))));
        const uint32_t rows    = (count + columns - 1) / columns;

        image.width  = columns * stride;
        image.height = rows * stride;
        image.rgba.assign(static_cast<size_t>(image.width) * image.height * 4, 0);
        // White everywhere, alpha 0: filtering at a glyph's edge then only fades alpha
        for (size_t p = 0; p < image.rgba.size(); p += 4) image.rgba[p] = image.rgba[p + 1] = image.rgba[p + 2] = 255;

        // Lucide glyphs fill the em square, so the em is the cell
        const float scale = stbtt_ScaleForMappingEmToPixels(&font, static_cast<float>(cell));
        std::vector<uint8_t> coverage(static_cast<size_t>(cell) * cell);

        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t codepoint = wanted[i];
            const uint32_t cellX     = (i % columns) * stride + kCellBorder;
            const uint32_t cellY     = (i / columns) * stride + kCellBorder;

            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetCodepointBitmapBox(&font, static_cast<int>(codepoint), scale, scale, &x0, &y0, &x1, &y1);
            const int glyphW = std::min(x1 - x0, static_cast<int>(cell));
            const int glyphH = std::min(y1 - y0, static_cast<int>(cell));

            if (glyphW > 0 && glyphH > 0) {
                std::fill(coverage.begin(), coverage.end(), uint8_t{0});
                stbtt_MakeCodepointBitmap(&font, coverage.data(), glyphW, glyphH, static_cast<int>(cell), scale, scale,
                                          static_cast<int>(codepoint));

                // Centred in the cell, on whole pixels
                const uint32_t offX = (cell - static_cast<uint32_t>(glyphW)) / 2;
                const uint32_t offY = (cell - static_cast<uint32_t>(glyphH)) / 2;
                for (int y = 0; y < glyphH; ++y) {
                    for (int x = 0; x < glyphW; ++x) {
                        const size_t dst = (static_cast<size_t>(cellY + offY + y) * image.width + cellX + offX + x) * 4;
                        image.rgba[dst + 3] = coverage[static_cast<size_t>(y) * cell + x];
                    }
                }
            }

            IconAtlasCell out;
            out.codepoint = codepoint;
            out.uv = {static_cast<float>(cellX) / static_cast<float>(image.width),
                      static_cast<float>(cellY) / static_cast<float>(image.height),
                      static_cast<float>(cellX + cell) / static_cast<float>(image.width),
                      static_cast<float>(cellY + cell) / static_cast<float>(image.height)};
            cells.push_back(out);
        }
        return true;
    }

    std::string EditorIconFontPath() {
#ifdef _WIN32
        wchar_t buffer[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return {};
        const std::filesystem::path path =
            std::filesystem::path(buffer).parent_path() / "resources" / "fonts" / "lucide.ttf";
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return {};
        const std::u8string utf8 = path.u8string();
        return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
#else
        return {};
#endif
    }

    // ── BillboardIconAtlas ─────────────────────────────────────────────────

    bool BillboardIconAtlas::Build(IRenderer* renderer, const uint8_t* ttf, const size_t ttfSize,
                                   const std::vector<uint32_t>& codepoints, const float cellPixels) {
        Release();
        if (!renderer) return false;

        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        if (!BakeIconAtlas(ttf, ttfSize, cellPixels, codepoints, image, cells)) {
            Log::Warning("Billboards: the icon atlas could not be baked - no icons in the Scene view");
            return false;
        }

        const TextureHandle texture = renderer->UploadTexture(image.rgba.data(), image.width, image.height, false);
        if (texture == INVALID_TEXTURE) {
            Log::Warning("Billboards: the icon atlas upload failed - no icons in the Scene view");
            return false;
        }

        m_renderer   = renderer;
        m_texture    = texture;
        m_cellPixels = ClampIconCellPixels(cellPixels);
        m_cells      = std::move(cells); // BakeIconAtlas writes them in codepoint order
        return true;
    }

    bool BillboardIconAtlas::BuildFromFile(IRenderer* renderer, const std::string& fontPath,
                                           const std::vector<uint32_t>& codepoints, const float cellPixels) {
        Release();
        std::vector<uint8_t> ttf;
        if (fontPath.empty() || !ReadWholeFile(fontPath, ttf)) {
            Log::Warning("Billboards: icon font '{}' not found - no icons in the Scene view", fontPath);
            return false;
        }
        return Build(renderer, ttf.data(), ttf.size(), codepoints, cellPixels);
    }

    void BillboardIconAtlas::Release() {
        if (m_renderer && m_texture != INVALID_TEXTURE) m_renderer->DestroyTexture(m_texture);
        m_renderer   = nullptr;
        m_texture    = INVALID_TEXTURE;
        m_cellPixels = 0.f;
        m_cells.clear();
    }

    bool BillboardIconAtlas::UvFor(const uint32_t codepoint, vec4* outUv) const {
        const auto it = std::lower_bound(m_cells.begin(), m_cells.end(), codepoint,
                                         [](const IconAtlasCell& c, const uint32_t cp) { return c.codepoint < cp; });
        if (it == m_cells.end() || it->codepoint != codepoint) return false;
        if (outUv) *outUv = it->uv;
        return true;
    }

    bool BillboardIconAtlas::UvFor(const char* glyph, vec4* outUv) const {
        const uint32_t codepoint = EditorIcons::CodepointOf(glyph);
        return codepoint != 0 && UvFor(codepoint, outUv);
    }

} // namespace nox::editor