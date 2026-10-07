#pragma once

#include <cstdint>
#include <string>
#include <vector>

// ── Packaging (Phase 22, Step 4) ───────────────────────────────────────────
//
// Builds a folder that runs the game on a PC without the source tree:
//
//   <outDir>/
//     nox_game.exe, every engine DLL, game.dll, *.hlsl   ← from binDir
//     project.noxproject                                 ← <gameDir>/project.noxproject
//     scenes/... (every .noxscene, same relative path)   ← <gameDir>/assets
//     assets/<uuid>.noxmesh | .noxtex | .noxmtl           ← cooked from <gameDir>/assets
//     .noxpackage                                        ← marker, see below
//
// What is NOT packaged: engine.scripting.dll (no hot reload, Decision G),
// the scripting module's temporary game copies, engine.debugdraw.dll unless
// asked for, editor.exe and every other .exe, debug symbols, source assets
// and their .meta files, editor state.
//
// Every scene is checked first: a scene that isn't a current .noxscene (an
// old file with a materials table, version < 3, or one from a newer engine)
// fails the package — the runtime couldn't draw it correctly (F8). Open and
// save it in the editor to upgrade it.
//
// Safety: outDir must be missing, empty, or a previous package (it holds
// the .noxpackage marker). Only then is it emptied — packaging never deletes
// a folder it didn't create.

struct PackageOptions {
    bool includeDebugDraw = false; // engine.debugdraw.dll (nox_game --debug-draw)
};

struct PackageResult {
    uint32_t cookedAssets = 0;
    uint32_t scenes       = 0;
    uint32_t binaries     = 0;          // files copied from binDir
    std::vector<std::string> errors;    // empty on success; each is also logged
};

// gameDir: the folder with assets/ and project.noxproject (the repo's game/).
// binDir:  the build output with nox_game.exe and the DLLs.
// Returns true only if the package is complete; on failure outDir may hold a
// partial package (with the marker, so the next run can replace it).
bool PackageGame(const char* gameDir, const char* binDir, const char* outDir, const PackageOptions& options,
                 PackageResult* outResult = nullptr);

// The scene-file check on its own: true for a .noxscene the runtime can load
// as it is (format "noxscene", version 3 to NOX_SCENE_VERSION, no
// top-level materials table). error (optional) says why not.
bool IsPackagableScene(const std::string& text, std::string* error);

// Which build outputs belong in a package (by file name, case-insensitive).
// Exposed for the tests.
bool IsPackagedBinary(const std::string& fileName, const PackageOptions& options);
