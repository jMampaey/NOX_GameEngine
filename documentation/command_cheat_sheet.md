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
| `nox test` | Build and run `engine.tests` |
| `nox test "*wrong magic*"` | Only matching test cases |
| `nox test -Suite MeshLoader` | Only matching test suites (wildcards allowed; combine with a case pattern) |
| `nox test -ListSuites` | List all test suites (also works for `soak` / `asan`) |
| `nox ctest` | CTest exactly as CI runs it (soak excluded) |
| `nox soak` / `nox asan` | The nightly suites |
| `nox cook` | Cook all game assets into `bin\assets` |
| `nox analyze` | Clean `/analyze` build, list unique warnings, exit 1 if any |
| `nox ci` | Build, cook and ctest, like the push/PR job |
| `nox clean` | Delete `build\<Config>` |
| `nox help` | List all commands |

Add `-Config release` to any command for a Release build (default: debug). The analyze log is saved to `build\Analyze\analyze.log`.

One-time setup so `nox` works from any folder:

```powershell
# Allow local scripts (once per user)
Set-ExecutionPolicy -Scope CurrentUser RemoteSigned

# Add the shortcut to your profile: notepad $PROFILE
function nox { & "C:\Programming\NOX_GameEngine\nox.ps1" @args }
```

Without the profile function, run it as `.\nox.ps1 build` from the repo root.

## Setup

Open a **Developer PowerShell for VS 2022** (x64) so `cl`, `ninja` and the Windows SDK are on the path. The presets find vcpkg through `VCPKG_ROOT`.

```powershell
# Once per machine: point the presets at vcpkg (new terminals pick it up)
setx VCPKG_ROOT "C:\vcpkg"

# Check the toolchain
cl
ninja --version
cmake --version   # 3.25 or newer
```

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
| `engine.tests` | Unit and integration tests |
| `engine.soak` | Soak tests (slow) |
| `engine.asan` | Allocator tests under AddressSanitizer |
| `engine.cooker` | Asset cooker CLI |
| `engine.renderer`, `engine.scene`, `engine.physics`, `engine.audio`, `engine.scripting`, `engine.platform`, `engine.debugdraw` | Engine module DLLs |

```powershell
cmake --build --preset debug --target game
cmake --build --preset debug --target engine.tests engine.soak
```

## Run

Everything lands in `build/<Config>/bin`; run from there so the DLLs and `assets/` resolve.

```powershell
# Editor
.\build\Debug\bin\editor.exe

# Cook all game assets (what CI does)
.\build\Debug\bin\engine.cooker.exe --all game\assets build\Debug\bin\assets

# Cook one source file
.\build\Debug\bin\engine.cooker.exe game\assets\cube.obj build\Debug\bin\assets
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

Test names must be ASCII and contain no `;` — CI rejects them otherwise.

## Static analysis

The `analyze` preset runs MSVC `/analyze` on first-party code (Phase 16). Baseline is zero, so any warning is new.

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

## CI

| Job | When | What |
| --- | --- | --- |
| `build-and-test` | Every push and PR | Test-name check, Debug build, asset cook, CTest |
| `nightly-soak` | 02:00 UTC | Soak + ASan |
| `static-analysis` | 02:00 UTC, or manual | `/analyze` warning count |

All three report to Discord. To run the nightly checks now: GitHub → **Actions → CI → Run workflow** (runs `build-and-test` and `static-analysis`; soak stays schedule-only). With the GitHub CLI:

```powershell
gh workflow run CI
gh run watch
```

Reproduce the CI test run locally before pushing:

```powershell
cmake --build --preset debug
.\build\Debug\bin\engine.cooker.exe --all game\assets build\Debug\bin\assets
ctest --test-dir build\Debug --output-on-failure -j1 --exclude-regex "engine\.soak"
```

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| `cl` or `ninja` not found | Use a Developer PowerShell for VS 2022 (x64) |
| Configure can't find a package | Check `VCPKG_ROOT`, then delete `build\<Config>` and configure again |
| Editor fails with `LoadLibraryA` error 126 | Stale or missing DLL: `cmake --build --preset debug --target editor` |
| `game.dll` won't link while the editor runs | The editor holds the DLL; rebuild through hot reload or close the editor |
| CTest reports `BAD_COMMAND` | A test name has a non-ASCII character or `;` |
| Analyze build looks clean but isn't | Rebuild with `--clean-first` |
| Assets missing at runtime | Re-run the cooker with `--all` into `build\<Config>\bin\assets` |