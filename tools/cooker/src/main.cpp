#include "cooker.hpp"

#include <cstdio>
#include <cstring>
#include <exception>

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
                "\n"
                "Supported sources: .obj  .png  .jpg  .jpeg  .tga\n"
                "Cooked files are named <cookedDir>/<uuid>.noxmesh|.noxtex; the UUID lives in\n"
                "<source>.meta, which is created on the first cook and should be committed.\n");
    }
}

int main(const int argc, char* argv[]) {
    // std::filesystem can throw (e.g. a file name that can't be represented in
    // the ANSI code page) — report it instead of crashing the CI job
    try {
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