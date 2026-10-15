#pragma once

#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class ComponentRegistry;
struct IRenderer;

// ── Billboard icon atlas (roadmap: Editor billboards & light gizmos, step 2)
//
// The Scene view draws a camera-facing icon for lights, cameras and other
// mesh-less entities (IRenderer::DrawBillboards). Those icons are the same
// Lucide glyphs the editor UI uses, rasterised here with stb_truetype into one
// RGBA texture: white everywhere, the glyph's coverage in alpha, so a
// billboard's tint colours it. lucide.ttf stays out of the renderer; the
// renderer only ever sees a texture and UV rects.
//
// Layout: a grid of square cells, one per codepoint, each with a 1 px empty
// border so linear filtering never pulls in a neighbour. A UV rect covers a
// cell's inside, not its border.
//
// No ImGui and no D3D12, so it is unit-tested (test_billboard_icons.cpp).

namespace nox::editor {

    // Cell sizes BakeIconAtlas accepts, in pixels (the icon's drawn size)
    inline constexpr float kMinIconCellPixels = 8.f;
    inline constexpr float kMaxIconCellPixels = 256.f;

    // One baked icon: its codepoint and where it is in the atlas
    struct IconAtlasCell {
        uint32_t codepoint = 0;
        vec4     uv;  // u0, v0, u1, v1
    };

    // The baked image: RGBA8, rows top to bottom
    struct IconAtlasImage {
        uint32_t             width  = 0;
        uint32_t             height = 0;
        std::vector<uint8_t> rgba;
    };

    // Rounds and clamps a cell size to kMinIconCellPixels..kMaxIconCellPixels (NaN: the minimum)
    float ClampIconCellPixels(float cellPixels);

    // The codepoints a billboard can show: EditorIcons::ForComponent of every
    // registered component, plus EditorIcons::Entity (the fallback). Sorted,
    // no duplicates. Game components with a .Icon() count too.
    std::vector<uint32_t> BillboardCodepoints(const ComponentRegistry& registry);

    // Bakes every codepoint the font has into one atlas, centred in its cell.
    // Codepoints the font doesn't contain get no cell. False (outputs empty)
    // when the data isn't a font or no codepoint could be baked.
    bool BakeIconAtlas(const uint8_t* ttf, size_t ttfSize, float cellPixels, const std::vector<uint32_t>& codepoints,
                       IconAtlasImage& image, std::vector<IconAtlasCell>& cells);

    // lucide.ttf next to the editor exe (resources/fonts/), as editor_theme.cpp
    // loads it. Empty when it isn't there.
    std::string EditorIconFontPath();

    // The atlas on the GPU: owns the texture, answers UV lookups.
    class BillboardIconAtlas {
    public:
        // Bakes and uploads (linear: the alpha is coverage, not colour).
        // Replaces a previous build. False leaves the atlas empty (Texture()
        // is INVALID_TEXTURE), so callers simply draw no billboards.
        bool Build(IRenderer* renderer, const uint8_t* ttf, size_t ttfSize, const std::vector<uint32_t>& codepoints,
                   float cellPixels);

        // Same, reading the font file first. False if it can't be read.
        bool BuildFromFile(IRenderer* renderer, const std::string& fontPath, const std::vector<uint32_t>& codepoints,
                           float cellPixels);

        // Destroys the texture; safe to call twice or on an empty atlas
        void Release();

        // The UV rect of a codepoint, or of a one-glyph UTF-8 string (an
        // EditorIcons value). False when the atlas has no cell for it.
        bool UvFor(uint32_t codepoint, vec4* outUv) const;
        bool UvFor(const char* glyph, vec4* outUv) const;

        [[nodiscard]] TextureHandle Texture() const { return m_texture; }
        [[nodiscard]] float         CellPixels() const { return m_cellPixels; }
        [[nodiscard]] bool          IsReady() const { return m_texture != INVALID_TEXTURE; }
        [[nodiscard]] const std::vector<IconAtlasCell>& Cells() const { return m_cells; }

    private:
        IRenderer*                 m_renderer   = nullptr; // the one that owns m_texture
        TextureHandle              m_texture    = INVALID_TEXTURE;
        float                      m_cellPixels = 0.f;
        std::vector<IconAtlasCell> m_cells; // sorted by codepoint
    };

} // namespace nox::editor