#pragma once

#include "icons_lucide.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

enum class BrowserItemKind : uint8_t; // content_browser_model.hpp
struct ComponentInfo;                 // reflection.hpp

// Editor icons (roadmap: Editor icons).
//
// Icons are glyphs from the Lucide icon font (editor/resources/fonts/lucide.ttf),
// merged into ImGui's default font by editor_theme.cpp. Panels never use raw
// ICON_LC_* codepoints: they use the names and lookups here, so the icon set
// can be swapped by changing this file, editor_icons.cpp and the generated
// header only.
//
// Every value is a UTF-8 string, so it goes straight into a label:
//     ImGui::Button(std::format("{} Play", EditorIcons::Play).c_str());
// Check nox::editor::IconsLoaded() (editor_theme.hpp) first: without the font
// file the glyphs would draw as '?', so callers keep their text labels.
//
// Large icons (Content Browser tiles) use the same strings, drawn with
// GetLargeIconFont() from editor_theme.hpp.
//
// No ImGui in here, so the mapping is unit-tested without an ImGui context.

namespace nox::editor::EditorIcons {

    // ── Fixed UI icons ─────────────────────────────────────────────────────
    // Each one is also in the icon table in editor_icons.cpp (a test checks
    // it), which is what puts its glyph into the font atlas.

    // Play toolbar
    inline constexpr const char* Play  = ICON_LC_PLAY;
    inline constexpr const char* Pause = ICON_LC_PAUSE;
    inline constexpr const char* Stop  = ICON_LC_SQUARE;
    inline constexpr const char* Step  = ICON_LC_STEP_FORWARD;

    // Gizmo toolbar
    inline constexpr const char* Move   = ICON_LC_MOVE_3D;
    inline constexpr const char* Rotate = ICON_LC_ROTATE_3D;
    inline constexpr const char* Scale  = ICON_LC_SCALE_3D;
    inline constexpr const char* World  = ICON_LC_GLOBE;
    inline constexpr const char* Local  = ICON_LC_BOX;

    // Navigation
    inline constexpr const char* Back         = ICON_LC_ARROW_LEFT;
    inline constexpr const char* Forward      = ICON_LC_ARROW_RIGHT;
    inline constexpr const char* ChevronRight = ICON_LC_CHEVRON_RIGHT;
    inline constexpr const char* ChevronDown  = ICON_LC_CHEVRON_DOWN;

    // Actions
    inline constexpr const char* Add       = ICON_LC_PLUS;
    inline constexpr const char* Import    = ICON_LC_IMPORT;
    inline constexpr const char* Search    = ICON_LC_SEARCH;
    inline constexpr const char* Rename    = ICON_LC_PENCIL;
    inline constexpr const char* Duplicate = ICON_LC_COPY;
    inline constexpr const char* Delete    = ICON_LC_TRASH_2;
    inline constexpr const char* Close     = ICON_LC_X;

    // File, Edit and Settings menus
    inline constexpr const char* NewFile  = ICON_LC_FILE_PLUS;
    inline constexpr const char* Open     = ICON_LC_FOLDER_OPEN;
    inline constexpr const char* Save     = ICON_LC_SAVE;
    inline constexpr const char* Undo     = ICON_LC_UNDO_2;
    inline constexpr const char* Redo     = ICON_LC_REDO_2;
    inline constexpr const char* Settings = ICON_LC_SETTINGS;
    inline constexpr const char* Project  = ICON_LC_SLIDERS_HORIZONTAL;
    inline constexpr const char* Layout   = ICON_LC_LAYOUT_DASHBOARD;
    inline constexpr const char* Exit     = ICON_LC_LOG_OUT;

    // An entity with no component that declares an icon (Scene Tree), and
    // the fallback for unknown component icon names
    inline constexpr const char* Entity = ICON_LC_SQUARE_DASHED;

    // ── Lookups ────────────────────────────────────────────────────────────

    // The icon for a Content Browser item kind; never nullptr for a valid kind
    const char* ForAssetKind(BrowserItemKind kind);

    // The icon with this Lucide name ("lightbulb", "move-3d"), as component
    // metadata names it (.Icon("lightbulb")), or nullptr when the editor's
    // icon table doesn't have it. Only names in the table work: the font
    // atlas holds only those glyphs.
    const char* ByName(std::string_view name);

    // The icon for an editor panel's window tab, by the panel's name
    // ("Scene Tree", "Console", ...), or nullptr for a panel without one.
    // EditorPanel::GetName() puts it in front of the title.
    const char* ForPanel(std::string_view label);

    // The icon for a component type: its .Icon("...") name through ByName,
    // or Entity when it has none, the name isn't in the editor's table, or
    // info is nullptr. Never nullptr.
    const char* ForComponent(const ComponentInfo* info);

    // The icon for an entity row in the Scene Tree: the icon of its "main"
    // component. Components in kMainComponentPriority win in that order
    // (a camera entity shows the camera even when it also has a mesh);
    // otherwise the first component, in the order given, that declares an
    // icon. nox.Transform never counts (every entity has one). Entity when
    // nothing qualifies. Never nullptr.
    const char* ForEntity(const ComponentInfo* const* components, uint32_t count);

    // Component names that decide an entity's icon first, highest priority
    // first. New engine components that should win (lights) go here.
    inline constexpr const char* kMainComponentPriority[] = {
        "nox.Camera",
        "nox.DirectionalLight",
        "nox.PointLight",
        "nox.Environment",
        "nox.CharacterController",
        "nox.Mesh",
        "nox.RigidBody",
    };

    // Every icon codepoint the editor uses, sorted and without duplicates.
    // editor_theme.cpp turns this into the font's glyph ranges.
    std::vector<uint32_t> Codepoints();

    // The codepoint of a one-glyph UTF-8 string (an icon), 0 for nullptr or ""
    uint32_t CodepointOf(const char* glyph);

} // namespace nox::editor::EditorIcons