#pragma once

namespace nox::editor {
    // Loads the editor font and applies the colour/metric theme.
    // Call after ImGui::CreateContext() and before the renderer backend builds the font atlas.
    void ApplyEditorTheme(float dpiScale = 1.0f);
}