#include "editor_plugins.hpp"

std::vector<EditorPlugins::Problem> EditorPlugins::Load(const std::string& folder, IPlayControls& controls) {
    EditorPluginContext context;
    context.play = &controls;
    return m_loader.Load(folder, context);
}

void EditorPlugins::Update() { m_loader.Update(); }
void EditorPlugins::Shutdown() { m_loader.Shutdown(); }
size_t EditorPlugins::Count() const { return m_loader.Count(); }