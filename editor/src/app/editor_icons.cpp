#include "editor_icons.hpp"
#include "icons_lucide.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace nox::editor::EditorIcons {
namespace {

    // Every icon the editor uses: its Lucide name (what component metadata
    // like .Icon("lightbulb") refers to) and its glyph. Adding an icon here is
    // what puts it into the font atlas.
    struct IconEntry {
        const char* name;
        const char* glyph;
    };

    constexpr IconEntry kIcons[] = {
        // Navigation and actions
        {"arrow-left",      ICON_LC_ARROW_LEFT},
        {"arrow-right",     ICON_LC_ARROW_RIGHT},
        {"chevron-down",    ICON_LC_CHEVRON_DOWN},
        {"chevron-right",   ICON_LC_CHEVRON_RIGHT},
        {"plus",            ICON_LC_PLUS},
        {"import",          ICON_LC_IMPORT},
        {"search",          ICON_LC_SEARCH},
        {"pencil",          ICON_LC_PENCIL},
        {"copy",            ICON_LC_COPY},
        {"trash-2",         ICON_LC_TRASH_2},
        {"x",               ICON_LC_X},

        // File and edit menus
        {"file",            ICON_LC_FILE},
        {"file-plus",       ICON_LC_FILE_PLUS},
        {"folder-open",     ICON_LC_FOLDER_OPEN},
        {"save",            ICON_LC_SAVE},
        {"undo-2",          ICON_LC_UNDO_2},
        {"redo-2",          ICON_LC_REDO_2},
        {"settings",        ICON_LC_SETTINGS},

        // Play toolbar
        {"play",            ICON_LC_PLAY},
        {"pause",           ICON_LC_PAUSE},
        {"square",          ICON_LC_SQUARE},

        // Gizmo toolbar
        {"move-3d",         ICON_LC_MOVE_3D},
        {"rotate-3d",       ICON_LC_ROTATE_3D},
        {"scale-3d",        ICON_LC_SCALE_3D},
        {"globe",           ICON_LC_GLOBE},
        {"box",             ICON_LC_BOX},

        // Asset kinds
        {"folder",          ICON_LC_FOLDER},
        {"image",           ICON_LC_IMAGE},
        {"map",             ICON_LC_MAP},
        {"palette",         ICON_LC_PALETTE},

        // Components and entities
        {"square-dashed",   ICON_LC_SQUARE_DASHED},
        {"camera",          ICON_LC_CAMERA},
        {"video",           ICON_LC_VIDEO},
        {"person-standing", ICON_LC_PERSON_STANDING},
        {"weight",          ICON_LC_WEIGHT},
        {"bug",             ICON_LC_BUG},
        {"heart",           ICON_LC_HEART},
        {"lightbulb",       ICON_LC_LIGHTBULB},
    };

    // First codepoint of a UTF-8 string (the icon literals are one codepoint each)
    uint32_t DecodeUtf8(const char* text) {
        const auto* s = reinterpret_cast<const unsigned char*>(text);
        if (s[0] < 0x80) return s[0];
        if ((s[0] & 0xE0) == 0xC0) return ((s[0] & 0x1Fu) << 6) | (s[1] & 0x3Fu);
        if ((s[0] & 0xF0) == 0xE0) return ((s[0] & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
        return ((s[0] & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
    }

} // namespace

const ImWchar* GlyphRanges() {
    static const std::vector<ImWchar> ranges = [] {
        std::vector<uint32_t> codepoints;
        for (const IconEntry& icon : kIcons) codepoints.push_back(DecodeUtf8(icon.glyph));
        std::sort(codepoints.begin(), codepoints.end());
        codepoints.erase(std::unique(codepoints.begin(), codepoints.end()), codepoints.end());

        // One [first, last] pair per run of consecutive codepoints, then 0
        std::vector<ImWchar> out;
        for (size_t i = 0; i < codepoints.size();) {
            size_t end = i;
            while (end + 1 < codepoints.size() && codepoints[end + 1] == codepoints[end] + 1) ++end;
            out.push_back(static_cast<ImWchar>(codepoints[i]));
            out.push_back(static_cast<ImWchar>(codepoints[end]));
            i = end + 1;
        }
        out.push_back(0);
        return out;
    }();
    return ranges.data();
}

} // namespace nox::editor::EditorIcons