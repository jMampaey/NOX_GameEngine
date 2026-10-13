#pragma once

#include <imgui.h> // ImWchar

// Editor icons (roadmap: Editor icons).
//
// Icons are glyphs from the Lucide icon font (editor/resources/fonts/lucide.ttf),
// merged into ImGui's default font by editor_theme.cpp. Panels never use raw
// ICON_LC_* codepoints: they go through the names and helpers here, so the icon
// set can be swapped by changing editor_icons.cpp and the generated header only.
//
// Step 1 (font loading) only needs the glyph ranges; the named icons and
// lookups (Play, ForAssetKind, ByName, ...) come in step 2.

namespace nox::editor::EditorIcons {

    // Zero-terminated ImGui glyph ranges covering exactly the icons the editor
    // uses (every entry in editor_icons.cpp's icon table), so the font atlas
    // only holds those glyphs instead of the whole font. Built once; the
    // pointer stays valid for the program's lifetime, as ImFontConfig needs.
    const ImWchar* GlyphRanges();

} // namespace nox::editor::EditorIcons