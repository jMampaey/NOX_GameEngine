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
//     assets/<uuid>.noxmesh | .noxtex | .noxmtl | ...    ← cooked from <gameDir>/assets
//     manifest.txt                                       ← what was cooked, and why
//     .noxpackage                                        ← marker, see below
//
// Only referenced assets are cooked (asset_references.hpp): the ones the
// packaged scenes reach, through materials, models and their remapped
// materials. Test models, unused textures and leftovers stay out of the
// build. options.allAssets cooks everything instead — for game code that
// loads an asset by a UUID no scene contains.
//
// Every scene and every reachable material is checked first. A package
// FAILS, before anything is written, when:
//   - a scene isn't a current .noxscene (an old file with a materials table,
//     version < 3, or one from a newer engine — F8; open and save it in the
//     editor to upgrade it)
//   - a scene or material references a UUID that is no asset — a deleted
//     texture, a material whose .meta was regenerated. The error names the
//     scene, the entity and the field, or the material.
//   - a source file that would be cooked has no line in the provenance list,
//     <gameDir>/assets/ASSETS.md (or the list is missing): every shipped
//     file needs a known origin and licence. See ParseProvenanceList.
//
// What is NOT packaged: engine.scripting.dll (no hot reload, Decision G),
// the scripting module's temporary game copies, engine.debugdraw.dll unless
// asked for, editor.exe and every other .exe, debug symbols, source assets
// and their .meta files, editor state.
//
// Safety: outDir must be missing, empty, or a previous package (it holds
// the .noxpackage marker). Only then is it emptied — packaging never deletes
// a folder it didn't create.

struct PackageOptions {
    bool includeDebugDraw = false; // engine.debugdraw.dll (nox_game --debug-draw)
    bool allAssets        = false; // cook every asset, not only the referenced ones
};

struct PackageResult {
    uint32_t cookedAssets  = 0;
    uint32_t skippedAssets = 0;         // source files no packaged scene references (not cooked)
    uint32_t scenes        = 0;
    uint32_t binaries      = 0;         // files copied from binDir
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

// The source paths listed in ASSETS.md: the first `backticked` text of every
// Markdown table row ("| `models/Lantern.glb` | Khronos ... | CC0 |"),
// relative to game/assets with '/' separators. Header and separator rows
// have no backticks and are skipped. Exposed for the tests.
std::vector<std::string> ParseProvenanceList(const std::string& text);

// ── Engine package ─────────────────────────────────────────────────────────
//
// A folder that runs the editor on a PC without the source tree or a compiler:
//
//   <outDir>/
//     editor.exe, nox_game.exe, engine.cooker.exe   ← from binDir
//     every engine DLL (scripting and debug draw too), game.dll, third-party DLLs
//     *.hlsl, fonts, LICENSE-*.txt
//     resources/                                   ← binDir/resources (editor icons)
//     assets/                                      ← empty: the editor cooks into it
//     project/                                     ← gameDir: project.noxproject and
//                                                    assets/ (sources, .meta, scenes, ASSETS.md)
//     .noxpackage                                  ← marker, as for a game package
//
// The editor finds project/ next to editor.exe (EditorPaths). Levels, assets,
// materials, settings and game packages can all be made from it; changing
// game code needs the repository (game.dll is prebuilt). Never: tests, .pdb /
// .lib / .ilk, game.dll's hot-reload copies, the repository's .nox/ state.
// Same output-folder safety rule as PackageGame.

struct EnginePackageResult {
    uint32_t binaries     = 0;       // files copied from binDir's root
    uint32_t projectFiles = 0;       // files copied into project/
    std::vector<std::string> errors; // empty on success; each is also logged
};

// gameDir: the folder with assets/ and project.noxproject (the repo's game/).
// binDir:  the build output with editor.exe, nox_game.exe, the cooker and the DLLs.
bool PackageEngine(const char* gameDir, const char* binDir, const char* outDir,
                   EnginePackageResult* outResult = nullptr);

// Which build outputs belong in an engine package (by file name, case-insensitive).
bool IsEngineBinary(const std::string& fileName);

// Which build outputs belong in a package (by file name, case-insensitive).
// Exposed for the tests.
bool IsPackagedBinary(const std::string& fileName, const PackageOptions& options);