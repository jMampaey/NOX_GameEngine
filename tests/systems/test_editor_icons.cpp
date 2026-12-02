#include <doctest/doctest.h>
#include "editor_icons.hpp"
#include "content_browser_model.hpp" // BrowserItemKind
#include "component_registry.hpp"     // engine components and their .Icon()
#include "editor_panel.hpp"

#include <algorithm>
#include <cstring>
#include <string>

// ── Editor icons (roadmap: Editor icons, steps 2 and 4) ────────────────────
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
        EditorIcons::Play,  EditorIcons::Pause,   EditorIcons::Stop,   EditorIcons::Step,
        EditorIcons::Move,  EditorIcons::Rotate,  EditorIcons::Scale,
        EditorIcons::World, EditorIcons::Local,
        EditorIcons::Back,  EditorIcons::Forward, EditorIcons::ChevronRight, EditorIcons::ChevronDown,
        EditorIcons::Add,   EditorIcons::Import,  EditorIcons::Search,       EditorIcons::Rename,
        EditorIcons::Duplicate, EditorIcons::Delete, EditorIcons::Close,
        EditorIcons::NewFile, EditorIcons::Open, EditorIcons::Save, EditorIcons::Undo, EditorIcons::Redo,
        EditorIcons::Settings, EditorIcons::Project, EditorIcons::Layout, EditorIcons::Exit,
        EditorIcons::Entity,
    };

    // BrowserItemKind values in order - extend when a kind is appended
    constexpr BrowserItemKind kLastKind = BrowserItemKind::Environment;

    // A hand-built description: only the name and icon matter here
    ComponentInfo Info(const char* name, const char* icon) {
        ComponentInfo info;
        info.name = name;
        info.id   = HashComponentName(name);
        info.icon = icon;
        return info;
    }

    bool Same(const char* a, const char* b) {
        return a && b && std::strcmp(a, b) == 0;
    }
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

    // ── Component icons (step 4) ───────────────────────────────────────────

    TEST_CASE("ForComponent uses the component's icon or falls back to Entity") {
        const ComponentInfo light   = Info("test.Light", "lightbulb");
        const ComponentInfo none    = Info("test.None", nullptr);
        const ComponentInfo unknown = Info("test.Unknown", "anchor"); // well-formed, not in the table

        CHECK(Same(EditorIcons::ForComponent(&light), EditorIcons::ByName("lightbulb")));
        CHECK(Same(EditorIcons::ForComponent(&none), EditorIcons::Entity));
        CHECK(Same(EditorIcons::ForComponent(&unknown), EditorIcons::Entity));
        CHECK(Same(EditorIcons::ForComponent(nullptr), EditorIcons::Entity));
    }

    TEST_CASE("ForEntity picks the main component by priority") {
        const ComponentInfo transform = Info("nox.Transform", "move-3d");
        const ComponentInfo mesh      = Info("nox.Mesh", "box");
        const ComponentInfo body      = Info("nox.RigidBody", "weight");
        const ComponentInfo camera    = Info("nox.Camera", "video");
        const ComponentInfo health    = Info("game.Health", "heart");
        const ComponentInfo plain     = Info("game.Plain", nullptr);

        // Camera wins over mesh, whatever the order
        const ComponentInfo* cameraEntity[] = {&transform, &mesh, &camera};
        CHECK(Same(EditorIcons::ForEntity(cameraEntity, 3), EditorIcons::ByName("video")));

        // Mesh wins over rigid body
        const ComponentInfo* crate[] = {&transform, &body, &mesh};
        CHECK(Same(EditorIcons::ForEntity(crate, 3), EditorIcons::ByName("box")));

        // No priority component: the first one with an icon, never the transform
        const ComponentInfo* gameplay[] = {&transform, &plain, &health};
        CHECK(Same(EditorIcons::ForEntity(gameplay, 3), EditorIcons::ByName("heart")));

        // Only a transform, or nothing: the default
        const ComponentInfo* empty[] = {&transform};
        CHECK(Same(EditorIcons::ForEntity(empty, 1), EditorIcons::Entity));
        CHECK(Same(EditorIcons::ForEntity(nullptr, 0), EditorIcons::Entity));
        const ComponentInfo* withNull[] = {nullptr, &plain};
        CHECK(Same(EditorIcons::ForEntity(withNull, 2), EditorIcons::Entity));
    }

    TEST_CASE("Every engine component has an icon the editor can draw") {
        ComponentRegistry registry;
        RegisterAllComponents(registry, ComponentOwner::Engine);

        uint32_t engineComponents = 0;
        for (uint32_t i = 0; i < registry.Count(); ++i) {
            const ComponentInfo* info = registry.At(i);
            if (std::strncmp(info->name, "nox.", 4) != 0) continue;
            ++engineComponents;
            CAPTURE(std::string(info->name));
            REQUIRE(info->icon != nullptr);
            const char* glyph = EditorIcons::ByName(info->icon);
            REQUIRE(glyph != nullptr);
            CHECK(InAtlas(glyph));
        }
        CHECK(engineComponents >= 8); // Transform, Mesh, Material, RigidBody, CharacterController, Camera, ThirdPersonCamera, DebugShowcase
    }

    TEST_CASE("Every priority component name is an engine component") {
        ComponentRegistry registry;
        RegisterAllComponents(registry, ComponentOwner::Engine);
        for (const char* name : EditorIcons::kMainComponentPriority) {
            CAPTURE(std::string(name));
            CHECK(registry.Find(name) != nullptr);
        }
    }

    // ── Panel tabs ─────────────────────────────────────────────────────────

    TEST_CASE("Every editor panel has a tab icon in the atlas") {
        const char* panels[] = {"Scene Tree", "Inspector", "Materials", "Scene", "Game", "Performance",
                                "Assets", "Content Browser", "Console", "Preferences", "Project Settings"};
        for (const char* panel : panels) {
            CAPTURE(std::string(panel));
            const char* icon = EditorIcons::ForPanel(panel);
            REQUIRE(icon != nullptr);
            CHECK(InAtlas(icon));
        }
        CHECK(EditorIcons::ForPanel("Not A Panel") == nullptr);
        CHECK(EditorIcons::ForPanel("") == nullptr);
    }

    TEST_CASE("A panel's window name carries its icon, its ID never changes") {
        struct TestPanel : EditorPanel {
            TestPanel() : EditorPanel("Console") {}
            void Draw() override {}
        } panel;

        // No provider (tests, before the theme): the plain name
        CHECK(std::string(panel.GetName()) == "Console");
        CHECK(std::string(panel.GetLabel()) == "Console");

        // With icons: "<icon>  Console###Console"
        EditorPanel::SetIconProvider([](const char* label) { return EditorIcons::ForPanel(label); });
        CHECK(std::string(panel.GetName()) == std::string(EditorIcons::ForPanel("Console")) + "  Console###Console");
        CHECK(std::string(panel.GetLabel()) == "Console");

        // Provider without an icon (font missing): same ID, no icon
        EditorPanel::SetIconProvider([](const char*) -> const char* { return nullptr; });
        CHECK(std::string(panel.GetName()) == "Console###Console");

        EditorPanel::SetIconProvider(nullptr); // other tests see plain names
    }
}