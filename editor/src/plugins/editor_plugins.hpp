#pragma once

#include "i_editor_plugin.hpp"
#include "plugin_loader.hpp"

#include <cstddef>
#include <string>
#include <vector>

// ── EditorPlugins ──────────────────────────────────────────────────────────
//
// The plugin DLLs next to editor.exe. How to write one: i_editor_plugin.hpp.
// Loading itself is PluginLoader, shared with nox_game.exe's GamePlugins. The
// editor knows nothing about any single plugin.
//
//   Load     — every .dll directly in the folder, by file name. No folder: no
//              plugins and no message. A DLL that can't be used is unloaded
//              and reported; the others still start.
//   Update   — once per frame.
//   Shutdown — stops them in reverse order, then unloads the DLLs.
//
// Main thread only.

struct EditorPluginTraits {
    using Plugin   = IEditorPlugin;
    using Context  = EditorPluginContext;
    using LogLevel = EditorPluginLogLevel;

    static constexpr const char* kKind       = "Nox editor plugin";
    static constexpr const char* kCreate     = "CreateEditorPlugin";
    static constexpr const char* kDestroy    = "DestroyEditorPlugin";
    static constexpr const char* kGetVersion = "GetEditorPluginApiVersion";
    static constexpr uint32_t    kVersion    = NOX_EDITOR_PLUGIN_API_VERSION;
};

class EditorPlugins {
public:
    using Problem = PluginProblem; // for a toast; it's already logged

    // folder: absolute path. controls must outlive the plugins. Call once;
    // a second call without a Shutdown in between does nothing.
    std::vector<Problem> Load(const std::string& folder, IPlayControls& controls);
    void Update();
    void Shutdown(); // safe to call twice; the destructor does it too

    [[nodiscard]] size_t Count() const; // running plugins

private:
    PluginLoader<EditorPluginTraits> m_loader;
};