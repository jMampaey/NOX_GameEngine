#pragma once

struct ImFont;

namespace nox::editor {
    // Loads the editor fonts and applies the colour/metric theme.
    // Call after ImGui::CreateContext() and before the renderer backend builds the font atlas.
    // dpiScale: 1.0 at 100% Windows scaling, 1.5 at 150%, ...
    void ApplyEditorTheme(float dpiScale = 1.0f);

    // Larger bold font for toast titles and headings; nullptr if no TTF was found
    // (callers fall back to the default font).
    ImFont* GetTitleFont();

    // Larger regular font (18px) for dialog body text; nullptr if no TTF was found.
    ImFont* GetLargeFont();

    // Larger bold font (24px) for dialog headings; nullptr if no TTF was found.
    ImFont* GetHeadingFont();

    // The dpiScale passed to ApplyEditorTheme, for hand-sized UI (e.g. toasts)
    float GetDpiScale();

    // True when the icon font (resources/fonts/lucide.ttf next to the editor
    // exe) was found and merged into the default font. When false, callers
    // keep their text labels instead of drawing icon glyphs.
    bool IconsLoaded();

    // The font to draw a large icon (Content Browser tiles, drag preview)
    // about pixelSize pixels tall. Icon fonts are baked at a few sizes and
    // drawn at exactly one of them, never scaled, so they stay sharp:
    // *outSize receives the size to pass to ImDrawList::AddText - the
    // largest baked size <= pixelSize (the smallest when none fits). Only
    // meaningful when IconsLoaded().
    ImFont* GetIconFont(float pixelSize, float* outSize);
}