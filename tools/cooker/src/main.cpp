#include "cooker.hpp"
#include "package.hpp"

#include <cstdio>
#include <cstring>
#include <exception>
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <string>

// ── engine.cooker.exe ─────────────────────────────────────────────────────
//
// Usage:
//   engine.cooker.exe <source> <cookedDir>
//       Cooks one source file (.obj → .noxmesh; .png/.jpg/.jpeg/.tga → .noxtex)
//       to <cookedDir>/<uuid>.<ext>. The UUID comes from "<source>.meta",
//       which is created (with a new UUID) if it doesn't exist yet.
//
//   engine.cooker.exe --all <sourceRoot> <cookedDir>
//       Recursive batch cook of every supported source under <sourceRoot> —
//       what CI runs. Duplicate UUIDs are reported and fail the run.
//
//   engine.cooker.exe --package <gameDir> <outDir> [--debug-draw]
//       Builds a runnable game folder (Phase 22): cooks <gameDir>/assets into
//       <outDir>/assets, copies the scenes, project.noxproject, nox_game.exe
//       and the DLLs from the folder this cooker is in. See package.hpp.
//
// Exit code 0 on success, 1 on any failure (including duplicate UUIDs).
//
// The actual cook logic lives in cooker.cpp and is shared with AssetWatcher
// so both sites stay in sync automatically.

namespace {
    void PrintUsage() {
        fprintf(stderr,
                "Usage:\n"
                "  engine.cooker.exe <source> <cookedDir>\n"
                "  engine.cooker.exe --all <sourceRoot> <cookedDir>\n"
                "  engine.cooker.exe --package <gameDir> <outDir> [--debug-draw]\n"
                "\n"
                "Supported sources: .obj  .png  .jpg  .jpeg  .tga\n"
                "Cooked files are named <cookedDir>/<uuid>.noxmesh|.noxtex; the UUID lives in\n"
                "<source>.meta, which is created on the first cook and should be committed.\n");
    }

    // The folder engine.cooker.exe is in: the build output with nox_game.exe
    // and the DLLs a package copies
    std::string ExecutableDirectory() {
        char path[MAX_PATH] = {};
        const DWORD length  = GetModuleFileNameA(nullptr, path, MAX_PATH);
        const std::string file(path, length);
        const size_t slash = file.find_last_of("\\/");
        return slash == std::string::npos ? std::string(".") : file.substr(0, slash);
    }
}

int main(const int argc, char* argv[]) {
    // std::filesystem can throw (e.g. a file name that can't be represented in
    // the ANSI code page) — report it instead of crashing the CI job
    try {
        if ((argc == 4 || argc == 5) && strcmp(argv[1], "--package") == 0) {
            PackageOptions options;
            if (argc == 5) {
                if (strcmp(argv[4], "--debug-draw") != 0) {
                    PrintUsage();
                    return 1;
                }
                options.includeDebugDraw = true;
            }
            return PackageGame(argv[2], ExecutableDirectory().c_str(), argv[3], options) ? 0 : 1;
        }

        if (argc == 4 && strcmp(argv[1], "--all") == 0)
            return CookAll(argv[2], argv[3]) ? 0 : 1;

        if (argc == 3 && strncmp(argv[1], "--", 2) != 0)
            return CookSourceFile(argv[1], argv[2]) ? 0 : 1;
    } catch (const std::exception& e) {
        fprintf(stderr, "[cooker] error: %s\n", e.what());
        return 1;
    }

    PrintUsage();
    return 1;
}