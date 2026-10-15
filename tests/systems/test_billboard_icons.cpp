#include <doctest/doctest.h>
#include "billboard_icons.hpp"
#include "component_registry.hpp"
#include "editor_icons.hpp"
#include "support/stub_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

// ── Billboard icon atlas (roadmap: Editor billboards & light gizmos, step 2)
// Baking Lucide glyphs into the RGBA atlas the Scene view's billboards use,
// with the real lucide.ttf from editor/resources (NOX_EDITOR_RESOURCE_DIR,
// tests/CMakeLists.txt), and handing it to a renderer.

using namespace nox::editor;
namespace EditorIconsNs = nox::editor::EditorIcons;

namespace {
    std::vector<uint8_t> LoadLucide() {
        const std::filesystem::path path = std::filesystem::path(NOX_EDITOR_RESOURCE_DIR) / "fonts" / "lucide.ttf";
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    std::vector<uint32_t> EngineCodepoints() {
        ComponentRegistry registry;
        RegisterAllComponents(registry, ComponentOwner::Engine);
        return BillboardCodepoints(registry);
    }

    // Highest alpha inside a cell's UV rect
    uint8_t MaxAlphaIn(const IconAtlasImage& image, const vec4& uv) {
        const auto x0 = static_cast<uint32_t>(std::lround(uv.x * image.width));
        const auto y0 = static_cast<uint32_t>(std::lround(uv.y * image.height));
        const auto x1 = static_cast<uint32_t>(std::lround(uv.z * image.width));
        const auto y1 = static_cast<uint32_t>(std::lround(uv.w * image.height));
        uint8_t best = 0;
        for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x)
                best = std::max(best, image.rgba[(static_cast<size_t>(y) * image.width + x) * 4 + 3]);
        return best;
    }
}

TEST_SUITE("Billboard icon atlas") {

    TEST_CASE("Cell sizes are rounded and clamped") {
        CHECK(ClampIconCellPixels(32.4f) == 32.f);
        CHECK(ClampIconCellPixels(1.f) == kMinIconCellPixels);
        CHECK(ClampIconCellPixels(10000.f) == kMaxIconCellPixels);
        CHECK(ClampIconCellPixels(std::numeric_limits<float>::quiet_NaN()) == kMinIconCellPixels);
    }

    TEST_CASE("The codepoints cover every engine component and the fallback") {
        ComponentRegistry registry;
        RegisterAllComponents(registry, ComponentOwner::Engine);
        const std::vector<uint32_t> codepoints = BillboardCodepoints(registry);

        CHECK(std::is_sorted(codepoints.begin(), codepoints.end()));
        CHECK(std::adjacent_find(codepoints.begin(), codepoints.end()) == codepoints.end());
        CHECK(std::binary_search(codepoints.begin(), codepoints.end(),
                                 EditorIconsNs::CodepointOf(EditorIconsNs::Entity)));
        for (uint32_t i = 0; i < registry.Count(); ++i) {
            CAPTURE(std::string(registry.At(i)->name));
            CHECK(std::binary_search(codepoints.begin(), codepoints.end(),
                                     EditorIconsNs::CodepointOf(EditorIconsNs::ForComponent(registry.At(i)))));
        }
    }

    TEST_CASE("An empty registry still has the fallback icon") {
        const ComponentRegistry registry;
        const std::vector<uint32_t> codepoints = BillboardCodepoints(registry);
        REQUIRE(codepoints.size() == 1);
        CHECK(codepoints[0] == EditorIconsNs::CodepointOf(EditorIconsNs::Entity));
    }

    TEST_CASE("Every engine component's icon gets a cell with a glyph in it") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());
        const std::vector<uint32_t> codepoints = EngineCodepoints();

        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        REQUIRE(BakeIconAtlas(ttf.data(), ttf.size(), 32.f, codepoints, image, cells));
        CHECK(image.rgba.size() == static_cast<size_t>(image.width) * image.height * 4);
        REQUIRE(cells.size() == codepoints.size());

        for (size_t i = 0; i < cells.size(); ++i) {
            CAPTURE(cells[i].codepoint);
            CHECK(cells[i].codepoint == codepoints[i]);
            CHECK(MaxAlphaIn(image, cells[i].uv) > 128); // a drawn glyph, not an empty cell
        }
    }

    TEST_CASE("UV rects are in range, cell-sized and never overlap") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        REQUIRE(BakeIconAtlas(ttf.data(), ttf.size(), 24.f, EngineCodepoints(), image, cells));

        for (const IconAtlasCell& cell : cells) {
            CHECK(cell.uv.x >= 0.f);
            CHECK(cell.uv.y >= 0.f);
            CHECK(cell.uv.z <= 1.f);
            CHECK(cell.uv.w <= 1.f);
            CHECK((cell.uv.z - cell.uv.x) * image.width == doctest::Approx(24.f));
            CHECK((cell.uv.w - cell.uv.y) * image.height == doctest::Approx(24.f));
        }
        for (size_t a = 0; a < cells.size(); ++a)
            for (size_t b = a + 1; b < cells.size(); ++b) {
                const vec4& p = cells[a].uv;
                const vec4& q = cells[b].uv;
                const bool  apart = p.z <= q.x || q.z <= p.x || p.w <= q.y || q.w <= p.y;
                CHECK(apart);
            }
    }

    TEST_CASE("The atlas is white, coverage only in alpha, with an empty border") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        REQUIRE(BakeIconAtlas(ttf.data(), ttf.size(), 32.f, EngineCodepoints(), image, cells));
        bool white = true;
        for (size_t p = 0; p < image.rgba.size(); p += 4)
            white = white && image.rgba[p] == 255 && image.rgba[p + 1] == 255 && image.rgba[p + 2] == 255;
        CHECK(white);

        // The first cell starts one pixel in: row 0 and column 0 are empty
        bool emptyEdge = true;
        for (uint32_t x = 0; x < image.width; ++x) emptyEdge = emptyEdge && image.rgba[x * 4 + 3] == 0;
        for (uint32_t y = 0; y < image.height; ++y)
            emptyEdge = emptyEdge && image.rgba[static_cast<size_t>(y) * image.width * 4 + 3] == 0;
        CHECK(emptyEdge);
    }

    TEST_CASE("Codepoints the font lacks get no cell") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        const std::vector<uint32_t> codepoints = {EditorIconsNs::CodepointOf(EditorIconsNs::Entity), 0x41 /* 'A' */};
        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        REQUIRE(BakeIconAtlas(ttf.data(), ttf.size(), 32.f, codepoints, image, cells));
        REQUIRE(cells.size() == 1);
        CHECK(cells[0].codepoint == codepoints[0]);
    }

    TEST_CASE("Bad input bakes nothing") {
        const std::vector<uint8_t> junk(256, 0x5A);
        IconAtlasImage             image;
        std::vector<IconAtlasCell> cells;
        CHECK_FALSE(BakeIconAtlas(junk.data(), junk.size(), 32.f, {0xE000}, image, cells));
        CHECK_FALSE(BakeIconAtlas(nullptr, 0, 32.f, {0xE000}, image, cells));
        CHECK(image.rgba.empty());
        CHECK(cells.empty());

        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());
        CHECK_FALSE(BakeIconAtlas(ttf.data(), ttf.size(), 32.f, {}, image, cells));
    }

    TEST_CASE("The atlas uploads as a linear texture and is destroyed on Release") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        RecordingRenderer  renderer;
        BillboardIconAtlas atlas;
        CHECK_FALSE(atlas.IsReady());

        REQUIRE(atlas.Build(&renderer, ttf.data(), ttf.size(), EngineCodepoints(), 32.f));
        CHECK(atlas.IsReady());
        CHECK(atlas.CellPixels() == 32.f);
        REQUIRE(renderer.textureSrgb.size() == 1);
        CHECK_FALSE(renderer.textureSrgb[0]);

        vec4 uv;
        CHECK(atlas.UvFor(EditorIconsNs::Entity, &uv));
        CHECK(atlas.UvFor(EditorIconsNs::ByName("lightbulb"), &uv));
        CHECK(uv.z > uv.x);
        CHECK_FALSE(atlas.UvFor(EditorIconsNs::Play, &uv)); // a UI icon, not a component's
        CHECK_FALSE(atlas.UvFor(static_cast<const char*>(nullptr), &uv));

        // A rebuild replaces the old texture
        REQUIRE(atlas.Build(&renderer, ttf.data(), ttf.size(), EngineCodepoints(), 48.f));
        CHECK(renderer.textureDestroys == 1);
        CHECK(atlas.CellPixels() == 48.f);

        atlas.Release();
        atlas.Release(); // twice is fine
        CHECK(renderer.textureDestroys == 2);
        CHECK_FALSE(atlas.IsReady());
        CHECK_FALSE(atlas.UvFor(EditorIconsNs::Entity, &uv));
    }

    TEST_CASE("A failed build leaves the atlas empty") {
        RecordingRenderer  renderer;
        BillboardIconAtlas atlas;
        const std::vector<uint8_t> junk(64, 0);
        CHECK_FALSE(atlas.Build(&renderer, junk.data(), junk.size(), EngineCodepoints(), 32.f));
        CHECK_FALSE(atlas.BuildFromFile(&renderer, "does/not/exist.ttf", EngineCodepoints(), 32.f));
        CHECK_FALSE(atlas.Build(nullptr, junk.data(), junk.size(), EngineCodepoints(), 32.f));
        CHECK_FALSE(atlas.IsReady());
        CHECK(renderer.textureUploads == 0);
    }
}