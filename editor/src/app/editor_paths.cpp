#include "editor_paths.hpp"

#include <algorithm>

namespace {
    // '/' separators, no trailing slash ("C:\nox\game\" -> "C:/nox/game")
    std::string Normalize(std::string path) {
        std::replace(path.begin(), path.end(), '\\', '/');
        while (path.size() > 1 && path.back() == '/' && !(path.size() == 3 && path[1] == ':')) path.pop_back();
        return path;
    }

    EditorPaths g_current;
}

bool EditorPaths::Resolve(const std::vector<std::string>& args, const std::string& exeDir, const Defaults& defaults,
                          bool (*hasProjectFile)(const std::string& dir), EditorPaths* out, std::string* error) {
    if (!out) return false;

    std::string projectDir, stateRoot, source;

    // 1. --project <dir>
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] != "--project") continue;
        if (i + 1 >= args.size() || args[i + 1].empty() || args[i + 1].rfind("--", 0) == 0) {
            if (error) *error = "--project needs a folder after it";
            return false;
        }
        projectDir = Normalize(args[i + 1]);
        stateRoot  = projectDir;
        source     = "--project";
        break;
    }

    // 2. A project next to editor.exe (an engine package)
    if (projectDir.empty() && !exeDir.empty()) {
        const std::string candidate = Normalize(exeDir) + "/project";
        if (hasProjectFile && hasProjectFile(candidate)) {
            projectDir = candidate;
            stateRoot  = candidate;
            source     = "next to editor.exe";
        }
    }

    // 3. The build's defaults: the repository's game/
    if (projectDir.empty()) {
        projectDir = Normalize(defaults.projectDir);
        stateRoot  = Normalize(defaults.stateRoot.empty() ? defaults.projectDir : defaults.stateRoot);
        source     = "build default";
    }

    EditorPaths paths;
    paths.projectDir     = projectDir;
    paths.assetSourceDir = projectDir + "/assets";
    paths.sceneDir       = projectDir + "/assets/scenes";
    paths.projectFile    = projectDir + "/project.noxproject";
    paths.stateRoot      = stateRoot;
    paths.source         = source;
    *out                 = paths;
    return true;
}

const EditorPaths& EditorPaths::Current() { return g_current; }

void EditorPaths::SetCurrent(const EditorPaths& paths) { g_current = paths; }