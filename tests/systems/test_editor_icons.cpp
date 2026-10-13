#include <doctest/doctest.h>
#include "editor_icons.hpp"
#include "content_browser_model.hpp" // BrowserItemKind

#include <algorithm>
#include <cstring>
#include <string>

// ── Editor icons (roadmap: Editor icons, step 2) ───────────────────────────
// The icon mapping without ImGui: named icons, asset kinds, lookups by name,
// and the codepoint list the font atlas is built from. A glyph that isn't in
// Codepoints() isn't in the atlas and would draw as '?'.

namespace EditorIcons = nox::editor::EditorIcons;

namespace {
    bool InAtlas(const char* glyph) {
        const std::vector<uint32_t> codepoints = EditorIcons::Codepoints();
        return std::binary_search(codepoints.begin(), codepoints.end(), EditorIcons::CodepointOf(glyph));
    }

    // Every named constant in editor_icons.hpp - add new ones here too
    const char* const kNamedIcons[] = {
        EditorIcons::Play,  EditorIcons::Pause,   EditorIcons::Stop,
        EditorIcons::Move,  EditorIcons::Rotate,  EditorIcons::Scale,
        EditorIcons::World, EditorIcons::Local,
        EditorIcons::Back,  EditorIcons::Forward, EditorIcons::ChevronRight, EditorIcons::ChevronDown,
        EditorIcons::Add,   EditorIcons::Import,  EditorIcons::Search,       EditorIcons::Rename,
        EditorIcons::Duplicate, EditorIcons::Delete, EditorIcons::Close,
        EditorIcons::NewFile, EditorIcons::Open, EditorIcons::Save, EditorIcons::Undo, EditorIcons::Redo,
        EditorIcons::Settings,
        EditorIcons::Entity,
    };

    // BrowserItemKind values in order - extend when a kind is appended
    constexpr BrowserItemKind kLastKind = BrowserItemKind::Material;
}

TEST_SUITE("EditorIcons") {

    TEST_CASE("CodepointOf decodes UTF-8 icon glyphs") {
        CHECK(EditorIcons::CodepointOf(ICON_LC_PLAY) == 0xE13C);
        CHECK(EditorIcons::CodepointOf("A") == 0x41);
        CHECK(EditorIcons::CodepointOf("\xc3\xa9") == 0xE9);       // two bytes
        CHECK(EditorIcons::CodepointOf("\xf0\x9f\x98\x80") == 0x1F600); // four bytes
        CHECK(EditorIcons::CodepointOf("") == 0);
        CHECK(EditorIcons::CodepointOf(nullptr) == 0);
    }

    TEST_CASE("Codepoints is sorted, unique and in Lucide's private-use range") {
        const std::vector<uint32_t> codepoints = EditorIcons::Codepoints();
        REQUIRE_FALSE(codepoints.empty());
        CHECK(std::is_sorted(codepoints.begin(), codepoints.end()));
        CHECK(std::adjacent_find(codepoints.begin(), codepoints.end()) == codepoints.end());
        for (const uint32_t c : codepoints) {
            CHECK(c >= ICON_MIN_LC);
            CHECK(c <= ICON_MAX_LC);
            CHECK(c <= 0xFFFF); // fits a 16-bit ImWchar
        }
    }

    TEST_CASE("Every named icon is one glyph and is in the atlas") {
        for (const char* icon : kNamedIcons) {
            REQUIRE(icon != nullptr);
            CHECK(std::strlen(icon) == 3); // one codepoint in U+E000..U+FFFF
            CHECK(InAtlas(icon));
        }
    }

    TEST_CASE("Every Content Browser item kind has an icon in the atlas") {
        for (uint32_t k = 0; k <= static_cast<uint32_t>(kLastKind); ++k) {
            const auto kind = static_cast<BrowserItemKind>(k);
            const char* icon = EditorIcons::ForAssetKind(kind);
            CAPTURE(k);
            REQUIRE(icon != nullptr);
            CHECK(InAtlas(icon));
        }
    }

    TEST_CASE("Item kinds get different icons") {
        std::vector<uint32_t> seen;
        for (uint32_t k = 0; k <= static_cast<uint32_t>(kLastKind); ++k)
            seen.push_back(EditorIcons::CodepointOf(EditorIcons::ForAssetKind(static_cast<BrowserItemKind>(k))));
        std::sort(seen.begin(), seen.end());
        CHECK(std::adjacent_find(seen.begin(), seen.end()) == seen.end());
    }

    TEST_CASE("ByName finds table icons and refuses unknown names") {
        CHECK(std::strcmp(EditorIcons::ByName("play"), EditorIcons::Play) == 0);
        CHECK(std::strcmp(EditorIcons::ByName("move-3d"), EditorIcons::Move) == 0);
        CHECK(EditorIcons::ByName("lightbulb") != nullptr);
        CHECK(EditorIcons::ByName("heart") != nullptr);

        CHECK(EditorIcons::ByName("") == nullptr);
        CHECK(EditorIcons::ByName("not-an-icon") == nullptr);
        CHECK(EditorIcons::ByName("Play") == nullptr); // names are Lucide's: lower case
        // In Lucide but not in the editor's table, so not in the atlas either
        CHECK(EditorIcons::ByName("anchor") == nullptr);
    }

    TEST_CASE("Every icon ByName returns is in the atlas") {
        const char* names[] = {"play", "folder", "box", "image", "map", "palette", "camera", "video",
                               "person-standing", "weight", "bug", "heart", "lightbulb", "square-dashed"};
        for (const char* name : names) {
            CAPTURE(std::string(name));
            const char* icon = EditorIcons::ByName(name);
            REQUIRE(icon != nullptr);
            CHECK(InAtlas(icon));
        }
    }
}