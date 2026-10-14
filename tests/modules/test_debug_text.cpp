#include <doctest/doctest.h>
#include "debug_text.hpp"
#include "support/test_paths.hpp"

#include <cmath>
#include <string>
#include <vector>

// ── Debug text (roadmap: Debug labels in the 3D view, step 1) ──────────────
// Baking the debug font and laying text out as glyph quads, without a GPU.
// The font is the real one: CMake copies it next to the test executable,
// like next to engine.renderer.dll.

namespace dt = nox::debugtext;

namespace {
    constexpr float kSize = 16.0f;

    // Baked once for the whole suite
    struct Baked {
        std::vector<uint8_t> ttf;
        dt::DebugFont        font;
        dt::DebugAtlas       atlas;
        bool                 ok = false;
    };

    const Baked& Font() {
        static const Baked baked = [] {
            Baked b;
            if (dt::LoadFontFile((TestPaths::ExeDir() + dt::kFontFileName).c_str(), b.ttf))
                b.ok = dt::BakeDebugFont(b.ttf.data(), b.ttf.size(), kSize, b.font, b.atlas);
            return b;
        }();
        return baked;
    }

    std::vector<dt::DebugGlyphQuad> Layout(const char* text, const uint32_t maxQuads = 256) {
        std::vector<dt::DebugGlyphQuad> quads(maxQuads);
        quads.resize(dt::LayoutDebugText(Font().font, text, quads.data(), maxQuads));
        return quads;
    }

    bool IsWhole(const float v) {
        return std::floor(v) == v;
    }

    bool SameUV(const dt::DebugGlyphQuad& q, const dt::DebugGlyph& g) {
        return q.u0 == g.u0 && q.v0 == g.v0 && q.u1 == g.u1 && q.v1 == g.v1;
    }
}

TEST_SUITE("DebugText") {

    TEST_CASE("The font is next to the executable and bakes") {
        const Baked& b = Font();
        REQUIRE(b.ok);
        CHECK(b.font.IsValid());
        CHECK(b.font.pixelSize == kSize);
        CHECK(b.font.ascent > 0);
        CHECK(b.font.descent < 0);
        CHECK(b.font.lineHeight >= b.font.ascent - b.font.descent - 0.01f);

        CHECK(b.atlas.width > 0);
        CHECK(b.atlas.height > 0);
        CHECK(b.atlas.pixels.size() == static_cast<size_t>(b.atlas.width) * b.atlas.height);
        CHECK(b.atlas.width <= 256); // 95 glyphs at 16 px are small
    }

    TEST_CASE("Every glyph is in the atlas and has coverage") {
        const Baked& b = Font();
        REQUIRE(b.ok);
        for (char c = dt::kFirstChar; c <= dt::kLastChar; ++c) {
            CAPTURE(static_cast<int>(c));
            const dt::DebugGlyph& g = b.font.Glyph(c);
            CHECK(g.advance > 0);
            CHECK(g.u0 >= 0.0f);
            CHECK(g.v0 >= 0.0f);
            CHECK(g.u1 <= 1.0f);
            CHECK(g.v1 <= 1.0f);
            if (c == ' ') continue;
            REQUIRE(g.width > 0);
            REQUIRE(g.height > 0);

            // Some pixel inside the glyph's rectangle is drawn
            const uint32_t x0 = static_cast<uint32_t>(std::lround(g.u0 * static_cast<float>(b.atlas.width)));
            const uint32_t y0 = static_cast<uint32_t>(std::lround(g.v0 * static_cast<float>(b.atlas.height)));
            uint32_t       covered = 0;
            for (uint32_t y = y0; y < y0 + static_cast<uint32_t>(g.height); ++y)
                for (uint32_t x = x0; x < x0 + static_cast<uint32_t>(g.width); ++x)
                    covered += b.atlas.pixels[static_cast<size_t>(y) * b.atlas.width + x] > 0 ? 1u : 0u;
            CHECK(covered > 0);
        }
    }

    TEST_CASE("The font is monospace") {
        const Baked& b = Font();
        REQUIRE(b.ok);
        const float advance = b.font.Glyph('0').advance;
        for (const char c : std::string("0123456789 .-:ABCxyz?"))
            CHECK(b.font.Glyph(c).advance == doctest::Approx(advance));
    }

    TEST_CASE("Larger sizes bake larger glyphs") {
        const Baked& b = Font();
        REQUIRE(b.ok);
        dt::DebugFont  big;
        dt::DebugAtlas bigAtlas;
        REQUIRE(dt::BakeDebugFont(b.ttf.data(), b.ttf.size(), kSize * 2.0f, big, bigAtlas));
        CHECK(big.Glyph('M').advance == doctest::Approx(b.font.Glyph('M').advance * 2.0f).epsilon(0.05));
        CHECK(big.Glyph('M').height > b.font.Glyph('M').height);
    }

    TEST_CASE("Bad input fails cleanly") {
        const Baked& b = Font();
        REQUIRE(b.ok);
        dt::DebugFont  font;
        dt::DebugAtlas atlas;

        const uint8_t junk[64] = {1, 2, 3, 4};
        CHECK_FALSE(dt::BakeDebugFont(junk, sizeof(junk), kSize, font, atlas));
        CHECK_FALSE(font.IsValid());
        CHECK(atlas.pixels.empty());

        CHECK_FALSE(dt::BakeDebugFont(nullptr, 0, kSize, font, atlas));
        CHECK_FALSE(dt::BakeDebugFont(b.ttf.data(), b.ttf.size(), 0.0f, font, atlas));
        CHECK_FALSE(dt::BakeDebugFont(b.ttf.data(), b.ttf.size(), dt::kMaxPixelSize * 2.0f, font, atlas));
        CHECK_FALSE(dt::BakeDebugFont(b.ttf.data(), b.ttf.size(), std::nanf(""), font, atlas));
        CHECK_FALSE(font.IsValid());
    }

    TEST_CASE("A missing font file is reported, not a crash") {
        std::vector<uint8_t> bytes = {42};
        CHECK_FALSE(dt::LoadFontFile((TestPaths::ExeDir() + "no_such_font.ttf").c_str(), bytes));
        CHECK(bytes.size() == 1); // untouched
        CHECK_FALSE(dt::LoadFontFile(nullptr, bytes));
        CHECK_FALSE(dt::LoadFontFile("", bytes));
    }

    TEST_CASE("One quad per visible character, in order") {
        REQUIRE(Font().ok);
        const auto quads = Layout("AB C");
        REQUIRE(quads.size() == 3); // the space takes room, has no quad
        CHECK(SameUV(quads[0], Font().font.Glyph('A')));
        CHECK(SameUV(quads[1], Font().font.Glyph('B')));
        CHECK(SameUV(quads[2], Font().font.Glyph('C')));
        CHECK(quads[0].x0 < quads[1].x0);
        CHECK(quads[1].x0 < quads[2].x0);

        // The space between B and C is one advance wide
        const float advance = Font().font.Glyph('B').advance;
        CHECK(quads[2].x0 - quads[1].x0 == doctest::Approx(2.0f * advance).epsilon(0.1));
        CHECK(dt::CountDebugGlyphs("AB C") == 3);
    }

    TEST_CASE("Text is centred on the anchor") {
        REQUIRE(Font().ok);
        const auto quads = Layout("HHHH");
        REQUIRE(quads.size() == 4);
        const float left   = quads.front().x0;
        const float right  = quads.back().x1;
        const float top    = quads.front().y0;
        const float bottom = quads.front().y1;
        CHECK(std::fabs(left + right) <= 2.0f); // within a pixel or so of the middle
        CHECK(std::fabs(top + bottom) <= 3.0f); // capitals sit around the anchor
        CHECK(top < 0.0f);
        CHECK(bottom > 0.0f);
    }

    TEST_CASE("Quads are on whole pixels and sized like their glyph") {
        REQUIRE(Font().ok);
        const char* text  = "Speed: 12.5 m/s";
        const auto  quads = Layout(text);
        REQUIRE(quads.size() == dt::CountDebugGlyphs(text));
        for (const dt::DebugGlyphQuad& q : quads) {
            CHECK(IsWhole(q.x0));
            CHECK(IsWhole(q.y0));
            CHECK(IsWhole(q.x1));
            CHECK(IsWhole(q.y1));
            CHECK(q.x1 > q.x0);
            CHECK(q.y1 > q.y0);
        }
        // Same glyph, same size
        const auto twice = Layout("ee");
        REQUIRE(twice.size() == 2);
        CHECK(twice[0].x1 - twice[0].x0 == twice[1].x1 - twice[1].x0);
        CHECK(twice[0].y0 == twice[1].y0);
    }

    TEST_CASE("Characters outside ASCII 32 to 126 become the fallback") {
        REQUIRE(Font().ok);
        const auto quads = Layout("a\tb\xc3\xa9");
        REQUIRE(quads.size() == 5); // a, ?, b, ?, ? (each UTF-8 byte is one)
        const dt::DebugGlyph& fallback = Font().font.Glyph(dt::kFallbackChar);
        CHECK(SameUV(quads[1], fallback));
        CHECK(SameUV(quads[3], fallback));
        CHECK(SameUV(quads[4], fallback));
        CHECK(SameUV(quads[2], Font().font.Glyph('b')));
    }

    TEST_CASE("Empty or invisible text gives nothing") {
        REQUIRE(Font().ok);
        CHECK(Layout("").empty());
        CHECK(Layout("   ").empty());
        CHECK(Layout(nullptr).empty());
        CHECK(dt::CountDebugGlyphs(nullptr) == 0);

        dt::DebugGlyphQuad quad;
        CHECK(dt::LayoutDebugText(dt::DebugFont{}, "abc", &quad, 1) == 0); // not baked
        CHECK(dt::LayoutDebugText(Font().font, "abc", nullptr, 8) == 0);
    }

    TEST_CASE("Text past the label limit is cut") {
        REQUIRE(Font().ok);
        const std::string longText(dt::kMaxTextLength + 20, 'x');
        CHECK(dt::CountDebugGlyphs(longText.c_str()) == dt::kMaxTextLength);
        CHECK(Layout(longText.c_str()).size() == dt::kMaxTextLength);
    }

    TEST_CASE("A label that doesn't fit the budget is dropped whole") {
        REQUIRE(Font().ok);
        CHECK(Layout("abcd", 4).size() == 4);
        CHECK(Layout("abcde", 4).empty()); // never "abcd"
        CHECK(Layout("ab de", 4).size() == 4); // the space costs nothing
        CHECK(Layout("a", 0).empty());
    }
}