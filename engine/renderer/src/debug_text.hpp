#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// ── debug_text.hpp ─────────────────────────────────────────────────────────
//
// The CPU half of debug text (roadmap: Debug labels in the 3D view, step 1):
// baking the debug font into an atlas, and laying a string out as glyph
// quads. No D3D12 here, so engine.tests compiles this file directly and
// checks it without a GPU. The renderer uploads the atlas and turns the
// quads into instances (step 2).
//
// Layout space: pixels, relative to the label's anchor on screen, x right and
// y down. Every quad corner is on a whole pixel, and the atlas is baked at the
// size it is drawn at, so text is never scaled and stays sharp.

namespace nox::debugtext {

    // ASCII 32..126 is baked. Anything else (control characters, every byte
    // of a UTF-8 sequence) is drawn as kFallbackChar.
    constexpr char     kFirstChar    = 32;
    constexpr char     kLastChar     = 126;
    constexpr uint32_t kGlyphCount   = kLastChar - kFirstChar + 1;
    constexpr char     kFallbackChar = '?';

    // Longest text laid out; the rest is cut. Matches DebugLabel::MAX_TEXT
    // (64, including the terminator) so a label never loses characters here.
    constexpr uint32_t kMaxTextLength = 63;

    // Sizes BakeDebugFont accepts (pixel height of the font)
    constexpr float kMinPixelSize = 6.0f;
    constexpr float kMaxPixelSize = 128.0f;

    // The file name next to engine.renderer.dll
    constexpr const char* kFontFileName = "JetBrainsMono-Regular.ttf";

    struct DebugGlyph {
        float    u0 = 0, v0 = 0, u1 = 0, v1 = 0; // atlas UVs
        float    xOffset = 0, yOffset = 0;      // top-left of the bitmap from the pen on the baseline
        float    width = 0, height = 0;         // bitmap size in pixels (0 for a space)
        float    advance = 0;                   // pen movement in pixels
    };

    struct DebugFont {
        float      pixelSize  = 0;
        float      ascent     = 0; // pixels above the baseline (positive)
        float      descent    = 0; // pixels below the baseline (negative, as in the font)
        float      lineHeight = 0; // ascent - descent + line gap
        DebugGlyph glyphs[kGlyphCount];

        [[nodiscard]] bool IsValid() const { return pixelSize > 0; }
        // c must be in kFirstChar..kLastChar
        [[nodiscard]] const DebugGlyph& Glyph(const char c) const { return glyphs[c - kFirstChar]; }
    };

    // One R8 texture: 0 = empty, 255 = fully covered
    struct DebugAtlas {
        uint32_t             width  = 0;
        uint32_t             height = 0;
        std::vector<uint8_t> pixels; // width * height, rows top to bottom
    };

    // One glyph on screen, in layout space (see the file comment)
    struct DebugGlyphQuad {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    };

    // Reads a whole font file. False (out untouched) if it can't be read,
    // is empty or is larger than 16 MB.
    bool LoadFontFile(const char* path, std::vector<uint8_t>& out);

    // Bakes ASCII 32..126 at pixelSize. On failure (not a font, size out of
    // range, no atlas size fits) returns false and leaves font and atlas
    // invalid/empty.
    bool BakeDebugFont(const uint8_t* ttf, size_t ttfSize, float pixelSize, DebugFont& font, DebugAtlas& atlas);

    // Number of quads LayoutDebugText produces for text: one per visible
    // character (spaces take room but have no quad), at most kMaxTextLength
    // characters. 0 for null or empty text.
    uint32_t CountDebugGlyphs(const char* text);

    // Where the anchor is on the text
    enum class TextAlign : uint8_t {
        Center,  // centred on the anchor: world-space labels (DrawDebugText)
        TopLeft, // the anchor is the top-left corner of the line: screen text (DrawScreenText)
    };

    // Lays text out around the anchor and writes the quads to out. Center:
    // horizontally on the advance width, vertically on the ascent..descent
    // box. TopLeft: the pen starts at x 0, the top of the ascent..descent box
    // at y 0. Returns how many were written. If they don't all fit in
    // maxQuads, nothing is written and 0 is returned: a label is drawn whole
    // or not at all. An invalid font, null or empty text also give 0.
    uint32_t LayoutDebugText(const DebugFont& font, const char* text, DebugGlyphQuad* out, uint32_t maxQuads,
                             TextAlign align = TextAlign::Center);

} // namespace nox::debugtext