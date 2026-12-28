#pragma once

#include <string>
#include <vector>

// ── EditorPaths ────────────────────────────────────────────────────────────
//
// Where the editor's project lives, found at startup instead of compiled in,
// so a packaged editor (PackageEngine) works on a PC without the repository.
//
// The project is a folder with project.noxproject and assets/ (the repo's
// game/). It is found, first match wins:
//   1. --project <dir> on the command line
//   2. <editor.exe folder>/project, if it has a project.noxproject
//      (an engine package)
//   3. the compiled-in defaults: the game this build is for (NOX_GAME_DIR in
//      CMake), normally the repository's game/
//
// From the project folder:
//   assetSourceDir  <project>/assets           what the asset watcher reads
//   sceneDir        <project>/assets/scenes    where the file dialogs start
//   projectFile     <project>/project.noxproject
//   stateRoot       where .nox/ (dock layout, editor state) goes: the
//                   repository root for its own game/, else the project
//                   folder itself
//
// All paths use '/' and have no trailing slash. Pure: no file is read except
// the existence check of rule 2 (passed in, so tests needn't touch the disk).

struct EditorPaths {
    std::string projectDir;
    std::string assetSourceDir;
    std::string sceneDir;
    std::string projectFile;
    std::string stateRoot;

    // How the project was found, for the log: "--project", "next to editor.exe", "build default"
    std::string source;

    // The defaults compiled into this build (NOX_DEFAULT_PROJECT_DIR / _STATE_ROOT)
    struct Defaults {
        std::string projectDir;
        std::string stateRoot;
    };

    // Resolves the paths. args: the command line without the program name.
    // exeDir: the folder editor.exe is in. hasProjectFile: true if a folder
    // holds a project.noxproject. error (optional) is set, and false
    // returned, for "--project" without a folder after it.
    static bool Resolve(const std::vector<std::string>& args, const std::string& exeDir, const Defaults& defaults,
                        bool (*hasProjectFile)(const std::string& dir), EditorPaths* out,
                        std::string* error = nullptr);

    // The paths in use, set once by main() before anything reads them.
    static const EditorPaths& Current();
    static void SetCurrent(const EditorPaths& paths);
};