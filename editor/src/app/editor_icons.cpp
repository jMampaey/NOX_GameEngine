#include "editor_icons.hpp"
#include "content_browser_model.hpp" // BrowserItemKind
#include "reflection.hpp"            // ComponentInfo

#include <algorithm>
#include <cstring>

namespace nox::editor::EditorIcons {
    namespace {
        // Every icon the editor uses: its Lucide name (what component metadata
        // like .Icon("lightbulb") refers to) and its glyph. Adding an icon here is
        // what puts it into the font atlas; the named constants in the header
        // must be in here too (a test checks it).
        struct IconEntry {
            std::string_view name;
            const char* glyph;
        };

        constexpr IconEntry kIcons[] = {
            // Navigation and actions
            {"arrow-left", ICON_LC_ARROW_LEFT}, {"arrow-right", ICON_LC_ARROW_RIGHT},
            {"chevron-down", ICON_LC_CHEVRON_DOWN}, {"chevron-right", ICON_LC_CHEVRON_RIGHT}, {"plus", ICON_LC_PLUS},
            {"import", ICON_LC_IMPORT}, {"search", ICON_LC_SEARCH}, {"pencil", ICON_LC_PENCIL}, {"copy", ICON_LC_COPY},
            {"trash-2", ICON_LC_TRASH_2}, {"x", ICON_LC_X},

            // File, Edit and Settings menus
            {"file", ICON_LC_FILE}, {"file-plus", ICON_LC_FILE_PLUS}, {"folder-open", ICON_LC_FOLDER_OPEN},
            {"save", ICON_LC_SAVE}, {"undo-2", ICON_LC_UNDO_2}, {"redo-2", ICON_LC_REDO_2},
            {"settings", ICON_LC_SETTINGS}, {"sliders-horizontal", ICON_LC_SLIDERS_HORIZONTAL},
            {"layout-dashboard", ICON_LC_LAYOUT_DASHBOARD}, {"log-out", ICON_LC_LOG_OUT},

            // Play toolbar
            {"play", ICON_LC_PLAY}, {"pause", ICON_LC_PAUSE}, {"square", ICON_LC_SQUARE},
            {"step-forward", ICON_LC_STEP_FORWARD},

            // Gizmo toolbar
            {"move-3d", ICON_LC_MOVE_3D}, {"rotate-3d", ICON_LC_ROTATE_3D}, {"scale-3d", ICON_LC_SCALE_3D},
            {"globe", ICON_LC_GLOBE}, {"box", ICON_LC_BOX},

            // Asset kinds
            {"folder", ICON_LC_FOLDER}, {"image", ICON_LC_IMAGE}, {"map", ICON_LC_MAP}, {"palette", ICON_LC_PALETTE},
            {"boxes", ICON_LC_BOXES}, {"bone", ICON_LC_BONE}, {"film", ICON_LC_FILM},

            // Panels (window tabs)
            {"list-tree", ICON_LC_LIST_TREE}, {"info", ICON_LC_INFO}, {"clapperboard", ICON_LC_CLAPPERBOARD},
            {"gamepad-2", ICON_LC_GAMEPAD_2}, {"activity", ICON_LC_ACTIVITY}, {"package", ICON_LC_PACKAGE},
            {"terminal", ICON_LC_TERMINAL},

            // Components and entities
            {"square-dashed", ICON_LC_SQUARE_DASHED}, {"camera", ICON_LC_CAMERA}, {"video", ICON_LC_VIDEO},
            {"person-standing", ICON_LC_PERSON_STANDING}, {"weight", ICON_LC_WEIGHT}, {"bug", ICON_LC_BUG},
            {"heart", ICON_LC_HEART}, {"lightbulb", ICON_LC_LIGHTBULB}, {"lightbulb", ICON_LC_LIGHTBULB},
            {"sun", ICON_LC_SUN}, {"scan", ICON_LC_SCAN}, {"sword", ICON_LC_SWORD},
        };
    } // namespace

    const char* ForAssetKind(const BrowserItemKind kind) {
        switch (kind) {
            case BrowserItemKind::Folder: return ICON_LC_FOLDER;
            case BrowserItemKind::Mesh: return ICON_LC_BOX;
            case BrowserItemKind::Texture: return ICON_LC_IMAGE;
            case BrowserItemKind::Scene: return ICON_LC_MAP;
            case BrowserItemKind::Material: return ICON_LC_PALETTE;
            case BrowserItemKind::Model: return ICON_LC_BOXES; // a file of meshes, materials and textures
            case BrowserItemKind::Skeleton: return ICON_LC_BONE;
            case BrowserItemKind::Animation: return ICON_LC_FILM;
            case BrowserItemKind::Environment: return ICON_LC_GLOBE; // same glyph as nox.Environment
        }
        return nullptr; // not a BrowserItemKind value
    }

    const char* ByName(const std::string_view name) {
        for (const IconEntry& icon: kIcons) if (icon.name == name) return icon.glyph;
        return nullptr;
    }

    const char* ForPanel(const std::string_view label) {
        struct PanelIcon {
            std::string_view label;
            const char* glyph;
        };
        static constexpr PanelIcon kPanels[] = {
            {"Scene Tree", ICON_LC_LIST_TREE}, {"Inspector", ICON_LC_INFO}, {"Materials", ICON_LC_PALETTE},
            {"Scene", ICON_LC_CLAPPERBOARD}, {"Game", ICON_LC_GAMEPAD_2}, {"Performance", ICON_LC_ACTIVITY},
            {"Assets", ICON_LC_PACKAGE}, {"Content Browser", ICON_LC_FOLDER_OPEN}, {"Console", ICON_LC_TERMINAL},
            {"Preferences", ICON_LC_SETTINGS}, {"Project Settings", ICON_LC_SLIDERS_HORIZONTAL},
        };
        for (const PanelIcon& panel: kPanels) if (panel.label == label) return panel.glyph;
        return nullptr;
    }

    const char* ForComponent(const ComponentInfo* info) {
        if (info && info->icon) if (const char* glyph = ByName(info->icon)) return glyph;
        return Entity;
    }

    const char* ForEntity(const ComponentInfo* const* components, const uint32_t count) {
        if (!components) return Entity;

        // Highest-priority component the entity has
        for (const char* wanted: kMainComponentPriority)
            for (uint32_t i = 0; i < count; ++i)
                if (components[i] && components[i]->name && std::strcmp(components[i]->name, wanted) == 0) return
                        ForComponent(components[i]);

        // Otherwise the first one that declares an icon the editor has
        for (uint32_t i = 0; i < count; ++i) {
            const ComponentInfo* info = components[i];
            if (!info || !info->icon) continue;
            if (info->name && std::strcmp(info->name, "nox.Transform") == 0) continue;
            if (const char* glyph = ByName(info->icon)) return glyph;
        }
        return Entity;
    }

    std::vector<uint32_t> Codepoints() {
        std::vector<uint32_t> codepoints;
        codepoints.reserve(std::size(kIcons));
        for (const IconEntry& icon: kIcons) codepoints.push_back(CodepointOf(icon.glyph));
        std::sort(codepoints.begin(), codepoints.end());
        codepoints.erase(std::unique(codepoints.begin(), codepoints.end()), codepoints.end());
        return codepoints;
    }

    uint32_t CodepointOf(const char* glyph) {
        if (!glyph || !glyph[0]) return 0;
        const auto* s = reinterpret_cast<const unsigned char*>(glyph);
        if (s[0] < 0x80) return s[0];
        if ((s[0] & 0xE0) == 0xC0) return ((s[0] & 0x1Fu) << 6) | (s[1] & 0x3Fu);
        if ((s[0] & 0xF0) == 0xE0) return ((s[0] & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
        return ((s[0] & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
    }
} // namespace nox::editor::EditorIcons