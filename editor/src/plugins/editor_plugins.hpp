#pragma once

#include "i_editor_plugin.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

// ── EditorPlugins ──────────────────────────────────────────────────────────
//
// Loads the plugin DLLs next to editor.exe and runs them. How to write one:
// i_editor_plugin.hpp. The editor knows nothing about any single plugin.
//
//   Load     — every .dll directly in the folder, by file name. No folder: no
//              plugins and no message. A DLL that can't be used is unloaded
//              and reported; the others still start.
//   Update   — once per frame.
//   Shutdown — stops them in reverse order, then unloads the DLLs.
//
// Main thread only.

class EditorPlugins {
public:
    // A DLL that wasn't started, and why. For a toast; it's already logged.
    struct Problem {
        std::string file;    // file name, without the folder
        std::string message;
    };

    EditorPlugins();
    ~EditorPlugins(); // Shutdown

    EditorPlugins(const EditorPlugins&)            = delete;
    EditorPlugins& operator=(const EditorPlugins&) = delete;

    // folder: absolute path. controls must outlive the plugins. Call once;
    // a second call without a Shutdown in between does nothing.
    std::vector<Problem> Load(const std::string& folder, IPlayControls& controls);
    void Update();
    void Shutdown(); // safe to call twice

    [[nodiscard]] size_t Count() const; // running plugins

private:
    struct Plugin;
    std::vector<std::unique_ptr<Plugin>> m_plugins; // in start order
};