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
}