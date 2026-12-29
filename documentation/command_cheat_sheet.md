# Nox — Command Cheat Sheet

## Quick commands (nox.ps1)

Day to day, use `nox.ps1` in the repo root instead of the full commands below. It loads the MSVC environment itself, configures when the build folder is missing, and stops at the first failing step.

| Command | What it does |
| --- | --- |
| `nox build` | Configure if needed, build everything |
| `nox build game` | Build only the given targets |
| `nox rebuild` | Clean, then build everything (or `nox rebuild game` for given targets) |
| `nox targets` | List buildable targets (`nox targets engine` to filter, `-All` for object libraries) |
| `nox run` | Build the editor and start it from `bin` |
| `nox game` | Build the standalone runtime and start `nox_game.exe` from `bin` |
| `nox game --frames 120` | Extra arguments go to `nox_game.exe` (`--scene <path>`, `--frames <n>`, `--debug-draw`, `--view-mode <mode>`, `--stats`, `--plugins`, `--log-file`) |
| `nox game -ViewMode normals` | Start the game in a debug view mode: `lit`, `unlit`, `lighting-only`, `normals` (same as `--view-mode`; also with `nox package -Run`) |
| `nox package` | Package the sample game into `build\<Config>\package\game` (`-Run` starts `nox_game.exe` from it) |
| `nox package -Engine` | Package the engine (editor, runtime, cooker, DLLs, sample project) into `build\<Config>\package\engine` (`-Run` starts the editor from it; `--engine` works too) |
| `nox test` | Build and run `engine.tests` |
| `nox test "*wrong magic*"` | Only matching test cases |
| `nox test -Suite MeshLoader` | Only matching test suites (wildcards allowed; combine with a case pattern) |
| `nox test -ListSuites` | List all test suites (also works for `soak` / `asan`) |
| `nox test-game` | Build, package and run a tiny game outside the repo (`tests/separate_game`), to check that Nox works for more than its sample |
| `nox ctest` | CTest exactly as CI runs it (soak excluded) |
| `nox soak` / `nox asan` | The nightly suites |
| `nox cook` | Cook all game assets into `bin\assets` |
| `nox check` | Pre-push checks CI also runs, no build needed (test names) |
| `nox analyze` | Clean `/analyze` build, list unique warnings, exit 1 if any |
| `nox docs` | Generate the Doxygen API docs and report the warning count (`-Open` opens them) |
| `nox graph` | Render the CMake module dependency graph (`-Open` opens it) |
| `nox ci` | Check, build, cook, ctest and test-game: run it before a push |
| `nox clean` | Delete `build\<Config>` |
| `nox help` | List all commands |

Add `-Config release` to any command for a Release build (default: debug). The analyze log is saved to `build\Analyze\analyze.log`, the Doxygen warnings to `build\<Config>\docs\doxygen_warnings.txt`.

One-time setup so `nox` works from any folder:

```powershell
# Allow local scripts (once per user)
Set-ExecutionPolicy -Scope CurrentUser RemoteSigned

# Add the shortcut to your profile: notepad $PROFILE
function nox { & "C:\Programming\GameEngines\nox\nox.ps1" @args }
```

Without the profile function, run it as `.\nox.ps1 build` from the repo root.

### A game in its own folder

A folder with `project.noxproject`, `CMakeLists.txt` (one line: `nox_add_game()`), `src/` and `assets/scenes/`. In that folder, or any folder below it, these commands are for that game: `configure`, `build`, `rebuild`, `targets`, `run`, `game`, `package`, `cook` and `clean`. They start with a line that says which game it is.

```powershell
cd C:\Programming\MyGame
nox run                                     # the editor, with this game
nox game                                    # nox_game.exe, with this game
nox package -Config release                 # what you ship

nox run -GameDir C:\Programming\MyGame      # the same, from any other folder
```

- The build goes to Nox's `build\MyGame-Debug` or `build\MyGame-Release`. The first one takes long: it builds the engine again.
- The other commands (`test`, `analyze`, `docs`, ...) and `package -Engine` are for Nox itself. Run them from the Nox folder.

For CLion, put this in `CMakeUserPresets.json` in the Nox folder (not in Git), and enable the profile in *Settings → Build → CMake*. It shares the build folder with `nox`:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "mygame-debug",
      "displayName": "MyGame Debug",
      "inherits": "debug",
      "binaryDir": "${sourceDir}/build/MyGame-Debug",
      "cacheVariables": { "NOX_GAME_DIR": "C:/Programming/MyGame" }
    }
  ],
  "buildPresets": [
    { "name": "mygame-debug", "configurePreset": "mygame-debug" }
  ]
}
```

## Setup

### Tools

| Tool | Notes |
| --- | --- |
| Visual Studio 2022 | "Desktop development with C++" workload (MSVC `cl.exe`, Windows SDK) |
| CMake 3.25+ | Presets in `CMakePresets.json` |
| Ninja | `winget install Ninja-build.Ninja` |
| vcpkg | Cloned to `C:\vcpkg`, `bootstrap-vcpkg.bat` run once |
| CLion | Recommended IDE; reads the CMake presets directly. Put the Visual Studio toolchain above MinGW in *Settings → Build → Toolchains*. Free for students. |
| Doxygen + Graphviz | Optional, for `nox docs` / `nox graph`: `winget install DimitriVanHeesch.Doxygen` and `winget install Graphviz.Graphviz` |
| RenderDoc | GPU debugging; D3D12 debug layer output appears in CLion's **Debug** console, not the Run tab |

Open a **Developer PowerShell for VS 2022** (x64) so `cl`, `ninja` and the Windows SDK are on the path (`nox` does this itself). The presets find vcpkg through `VCPKG_ROOT`.

```powershell
# Once per machine: point the presets at vcpkg (new terminals pick it up)
setx VCPKG_ROOT "C:\vcpkg"

# Check the toolchain
cl
ninja --version
cmake --version   # 3.25 or newer
```

### Dependencies (vcpkg)

All dependencies are declared in `vcpkg.json` (manifest mode) and pinned by `vcpkg-configuration.json`. The first configure runs `vcpkg install` automatically.

| Package | Used by |
| --- | --- |
| `entt` | `engine.core`, `engine.scene` (ECS) |
| `imgui` (docking, DX12, Win32) | editor |
| `imguizmo` | editor (gizmos) |
| `joltphysics` | `engine.physics` |
| `miniaudio` | `engine.audio` |
| `nlohmann-json` | `.meta` files, scenes, settings (never `game.dll`) |
| `stb` | cooker (image loading) |
| `doctest` | tests |

To add a dependency: add it to `vcpkg.json` and run `nox configure`.

## Configure and build

Configure once per preset (again after editing a `CMakeLists.txt` or `vcpkg.json`), then build.

```powershell
cmake --preset debug
cmake --build --preset debug

cmake --preset release
cmake --build --preset release

# Rebuild everything from scratch
cmake --build --preset debug --clean-first

# Wipe a build folder completely (stale cache, toolchain change)
Remove-Item -Recurse -Force build\Debug
```

Build only what you need with `--target`:

| Target | What it is |
| --- | --- |
| `editor` | Editor exe — also builds every DLL it loads |
| `game` | Hot-reloadable game DLL (rebuild while the editor runs) |
| `game.runtime` | Standalone runtime, `nox_game.exe` |
| `game.package` | Packaged sample game in `build\<Config>\package\game` |
| `engine.package` | Engine package in `build\<Config>\package\engine` (editor + sample project) |
| `engine.tests` | Unit and integration tests |
| `engine.soak` | Soak tests (slow) |
| `engine.asan` | Allocator tests under AddressSanitizer |
| `engine.cooker` | Asset cooker and packager CLI |
| `engine.docs` | Doxygen API docs (only when Doxygen was found at configure time) |
| `engine.renderer`, `engine.scene`, `engine.physics`, `engine.audio`, `engine.input`, `engine.scripting`, `engine.platform`, `engine.debugdraw` | Engine module DLLs |

```powershell
cmake --build --preset debug --target game
cmake --build --preset debug --target engine.tests engine.soak
```

## Run

Everything lands in `build/<Config>/bin`; run from there so the DLLs and `assets/` resolve.

```powershell
# Editor (finds its project: --project, then <exe>\project, then the repo's game folder)
.\build\Debug\bin\editor.exe
.\build\Debug\bin\editor.exe --project C:\path\to\my_game

# Standalone game (the build lays out scenes, cooked assets and the project file in bin)
.\build\Debug\bin\nox_game.exe
.\build\Debug\bin\nox_game.exe --scene scenes\demo_arena.noxscene --frames 120

# Cook all game assets (what CI does)
.\build\Debug\bin\engine.cooker.exe --all game\assets build\Debug\bin\assets

# Cook one source file
.\build\Debug\bin\engine.cooker.exe game\assets\cube.obj build\Debug\bin\assets

# Package the game: only assets the scenes reference, each listed in ASSETS.md
# (--all-assets cooks everything, --debug-draw ships the debug-draw DLL)
.\build\Release\bin\engine.cooker.exe --package game build\Release\package\game

# Package the engine (needs a built editor and game.dll)
.\build\Release\bin\engine.cooker.exe --package-engine game build\Release\package\engine
```

### Tests

```powershell
# All tests through CTest, as CI runs them (soak excluded)
ctest --test-dir build\Debug --output-on-failure -j1 --exclude-regex "engine\.soak"

# Faster loop: run the doctest exe directly
.\build\Debug\bin\engine.tests.exe

# One suite or one case (wildcards allowed)
.\build\Debug\bin\engine.tests.exe --test-suite="MeshLoader"
.\build\Debug\bin\engine.tests.exe --test-case="*wrong magic*"

# List test names
.\build\Debug\bin\engine.tests.exe --list-test-cases

# Soak and ASan (nightly in CI)
cd build\Debug\bin
.\engine.soak.exe --reporters=console --duration=true
.\engine.asan.exe --reporters=console --duration=true
cd ..\..\..
```

Test names must be ASCII and contain no `;` — CI rejects them otherwise (`nox check` finds them without a build).

## Static analysis

The `analyze` preset runs MSVC `/analyze` on first-party code. Baseline is zero, so any warning is new.

```powershell
cmake --preset analyze

# Always --clean-first: Ninja only prints warnings for files it recompiles,
# so an incremental build can look clean when it isn't
cmake --build --preset analyze --clean-first 2>&1 | Tee-Object analyze.log

# Unique analysis warnings (a header warning repeats per .cpp)
Select-String -Path analyze.log -Pattern 'warning C(6|26|28|33)\d{3}' |
    ForEach-Object { $_.Line.Trim() } | Sort-Object -Unique
```

Fixing a false positive: suppress on the line with a reason — `#pragma warning(suppress: 6387) // reason` — never file-wide.

## API docs

```powershell
nox docs -Open     # build the Doxygen site, report warnings, open it
nox graph -Open    # module dependency graph only
```

The goal is 0 warnings: document new public API in `shared/include` with `///` in the same change. Pages for the site go in `docs/`; `documentation/` (this file, the design doc, the roadmap) is never published.

## CI

The workflows are in the repo but not running at the moment; `nox ci` runs the same steps locally.

| Job | When | What |
| --- | --- | --- |
| `build-and-test` | Every push and PR | Test-name check, Debug build, asset cook, CTest, packaging, `nox_game.exe --frames 120` from the package |
| `nightly-soak` | 02:00 UTC | Soak + ASan |
| `static-analysis` | 02:00 UTC, or manual | `/analyze` warning count |

All three report to Discord. To run the nightly checks now: GitHub → **Actions → CI → Run workflow** (runs `build-and-test` and `static-analysis`; soak stays schedule-only). With the GitHub CLI:

```powershell
gh workflow run CI
gh run watch
```

Reproduce the CI test run locally before pushing:

```powershell
nox ci
```

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| `cl` or `ninja` not found | Use `nox`, or a Developer PowerShell for VS 2022 (x64) |
| Configure can't find a package | Check `VCPKG_ROOT`, then delete `build\<Config>` and configure again |
| Editor fails with `LoadLibraryA` error 126 | Stale or missing DLL: `nox build editor` |
| Tests give random results or crash in a module call | A DLL built against an older interface header: `nox build` |
| `game.dll` won't link while the editor runs | The editor holds the DLL; rebuild through hot reload or close the editor |
| CTest reports `BAD_COMMAND` | A test name has a non-ASCII character or `;` (`nox check`) |
| Analyze build looks clean but isn't | Rebuild with `--clean-first` |
| Assets missing at runtime | Re-run the cooker with `--all` into `build\<Config>\bin\assets` |
| Packaging fails: source not listed in `ASSETS.md` | Add a row for that file to `game/assets/ASSETS.md` |
| Packaging fails: unknown asset UUID | A scene references a deleted asset; the error names the scene, entity and field |
| `nox package -editor` packages the game | The flag is `-Engine` (or `--engine`) |
| Engine package: "editor not built" | `nox build editor game` first, or use `nox package -Engine`, which builds them |
| `nox docs`: "Target engine.docs missing" | Doxygen was installed after configuring: `nox configure` |
| `nox.ps1` reports parse errors on strings | A non-ASCII character (e.g. an em dash) in a double-quoted string; keep the script ASCII |