<#
.SYNOPSIS
    Nox build helper - short commands for building, running, testing and analysing.

.EXAMPLE
    .\nox.ps1 build                 # configure if needed, build everything (Debug)
    .\nox.ps1 build game            # build one or more targets
    .\nox.ps1 rebuild               # clean + build everything (or given targets)
    .\nox.ps1 run                   # build + start the editor
    .\nox.ps1 game                  # build + start the standalone game (nox_game.exe)
    .\nox.ps1 game --frames 120     # extra args go to nox_game.exe
    .\nox.ps1 game -ViewMode normals  # debug view mode (lit, unlit, lighting-only, normals)
    .\nox.ps1 package               # package the game into build\<Config>\package\game
    .\nox.ps1 package -Run          # ...and start the game from that folder
    .\nox.ps1 package -Engine       # package the editor + sample project into build\<Config>\package\engine
    .\nox.ps1 package --engine -Run # (--engine works too) ...and start the editor from there
    .\nox.ps1 targets               # list every buildable target
    .\nox.ps1 test                  # build + run engine.tests
    .\nox.ps1 test "*wrong magic*"  # only matching test cases
    .\nox.ps1 test -Suite MeshLoader  # only one test suite (wildcards allowed)
    .\nox.ps1 test-game             # build, package and run a tiny game outside the repo
    .\nox.ps1 analyze               # clean /analyze build + unique warning list
    .\nox.ps1 check                 # pre-push checks (test names), no build
    .\nox.ps1 docs -Open            # generate the Doxygen API docs and open them
    .\nox.ps1 graph -Open           # render the CMake module dependency graph
    .\nox.ps1 build -Config release
    .\nox.ps1 run -GameDir C:\Programming\MyGame   # build, run, game, package, cook and clean
                                    # for a game in its own folder. Not needed when you are
                                    # in that folder already.
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [ValidateSet('help', 'configure', 'build', 'rebuild', 'targets', 'run', 'game', 'package', 'cook', 'test', 'test-game', 'ctest', 'soak', 'asan', 'analyze', 'check', 'docs', 'graph', 'ci', 'clean')]
    [string]$Command = 'help',

    [Parameter(Position = 1, ValueFromRemainingArguments = $true)]
    [string[]]$Args_ = @(),

    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',

    # The game to work on, in a folder of its own. Default: the game whose folder
    # you are in, else the sample project (game\)
    [string]$GameDir,

    # targets: also list internal object/interface libraries
    [switch]$All,

    # test / soak / asan: only run test suites matching this doctest pattern
    [string]$Suite,

    # test / soak / asan: list test suites instead of running them
    [switch]$ListSuites,

    # package: start nox_game.exe (or, with -Engine, editor.exe) from the package folder afterwards
    [switch]$Run,

    # package: package the engine (editor, runtime, cooker, sample project) instead of the game.
    # '--engine' after 'package' does the same.
    [switch]$Engine,

    # game / package -Run: debug view mode, passed on as --view-mode
    [ValidateSet('lit', 'unlit', 'lighting-only', 'normals')]
    [string]$ViewMode,

    # docs / graph: open the result in the default browser/viewer afterwards
    [switch]$Open
)

$ErrorActionPreference = 'Stop'

# ── Paths ──────────────────────────────────────────────────────────────────
$Root      = $PSScriptRoot
$Folder    = if ($Config -eq 'release') { 'Release' } else { 'Debug' }

# ── The game ───────────────────────────────────────────────────────────────
# Nox builds the sample project, or a game in a folder of its own (NOX_GAME_DIR,
# cmake\game_dir.cmake). Such a game has its own build folder: build\MyGame-Debug.

function Test-Inside([string]$Path, [string]$Parent) {
    $separator = [System.IO.Path]::DirectorySeparatorChar
    return ($Path.TrimEnd($separator) + $separator).StartsWith(
        $Parent.TrimEnd($separator) + $separator, [System.StringComparison]::OrdinalIgnoreCase)
}

# The folder of the game: -GameDir, else the first folder with a game from the
# current one upwards. $null for the sample.
function Find-Game {
    $here = (Get-Location -PSProvider FileSystem).ProviderPath
    if ($GameDir) {
        $dir = [System.IO.Path]::GetFullPath([System.IO.Path]::Combine($here, $GameDir))
        foreach ($needed in 'project.noxproject', 'CMakeLists.txt') {
            if (-not (Test-Path -LiteralPath (Join-Path $dir $needed))) { throw "-GameDir: there is no $needed in $dir" }
        }
    } else {
        $dir = $here
        while ($dir -and -not ((Test-Path -LiteralPath (Join-Path $dir 'project.noxproject')) -and
                               (Test-Path -LiteralPath (Join-Path $dir 'CMakeLists.txt')))) {
            $dir = [System.IO.Path]::GetDirectoryName($dir)
        }
    }
    if (-not $dir) { return $null }
    # Anywhere in the Nox repository means the sample, unless -GameDir says otherwise
    $sample = if ($GameDir) { Join-Path $Root 'game' } else { $Root }
    if (Test-Inside $dir $sample) { return $null }
    return $dir.TrimEnd('\', '/')
}

try { $OwnGame = Find-Game }
catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
if ($OwnGame) { $Folder = "$(Split-Path $OwnGame -Leaf)-$Folder" }
$GameRoot = if ($OwnGame) { $OwnGame } else { Join-Path $Root 'game' }

$BuildDir  = Join-Path $Root "build\$Folder"
$BinDir    = Join-Path $BuildDir 'bin'
$PackageRoot      = Join-Path $BuildDir 'package'
$GamePackageDir   = Join-Path $PackageRoot 'game'
$EnginePackageDir = Join-Path $PackageRoot 'engine'
$DocsDir   = Join-Path $BuildDir 'docs'
$GraphDir  = Join-Path $BuildDir 'graph'
$DotFile   = Join-Path $GraphDir 'nox.dot'
$SvgFile   = Join-Path $GraphDir 'nox_modules.svg'

# Default Graphviz install folders, used when dot.exe isn't on PATH
$DotFallbacks = @(
    (Join-Path $env:ProgramFiles 'Graphviz\bin\dot.exe'),
    (Join-Path ${env:ProgramFiles(x86)} 'Graphviz\bin\dot.exe')
)

# ── Helpers ────────────────────────────────────────────────────────────────

# Runs a native command and stops the script if it fails
function Invoke-Native {
    param([string]$Exe, [string[]]$Arguments)
    Write-Host "> $Exe $($Arguments -join ' ')" -ForegroundColor DarkGray
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed with exit code $LASTEXITCODE" }
}

# Loads the x64 MSVC environment when cl isn't on the path yet, so the script
# works from a plain PowerShell window, not only a Developer PowerShell.
function Initialize-Msvc {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) { return }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found - is Visual Studio installed?' }

    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'No Visual Studio install with the C++ x64 tools found.' }

    Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
    Write-Host "MSVC environment loaded from $vsPath" -ForegroundColor DarkGray
}

function Invoke-Configure([string]$Preset) {
    if (-not $env:VCPKG_ROOT) { throw 'VCPKG_ROOT is not set (setx VCPKG_ROOT "C:\vcpkg", then open a new terminal).' }
    $configureArgs = @('--preset', $Preset)
    # -B wins over the build folder in the preset
    if ($OwnGame) { $configureArgs += @('-B', $BuildDir, "-DNOX_GAME_DIR=$($OwnGame.Replace('\', '/'))") }
    Invoke-Native cmake $configureArgs
}

# Configures only when the build folder doesn't exist yet; CMake re-runs
# itself on build when a CMakeLists.txt changes.
function Initialize-Build([string]$Preset, [string]$Dir) {
    if (-not (Test-Path (Join-Path $Dir 'CMakeCache.txt'))) { Invoke-Configure $Preset }
}

# Finds an external tool on the path or in its default install folder.
# Installers like Doxygen's and Graphviz's don't always add themselves to PATH.
# -Optional returns $null instead of throwing when the tool isn't found.
function Find-Tool([string]$Exe, [string[]]$Fallbacks, [string]$InstallHint, [switch]$Optional) {
    $cmd = Get-Command $Exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($path in $Fallbacks) {
        if (Test-Path $path) { return $path }
    }
    if ($Optional) { return $null }
    throw "$Exe not found. Install with: $InstallHint (then open a new terminal)."
}

# The project's own targets. Ninja knows every target CMake generated; the
# real ones are top-level phony aliases ("editor: phony"). Filters out CMake's
# utility targets, its internal object-order helpers, and the output-file
# aliases Ninja adds next to each target (editor.exe, game.dll, CMakeCache.txt).
# -IncludeInternal keeps object and interface libraries, which only exist to
# feed other targets.
function Get-Targets([switch]$IncludeInternal) {
    Initialize-Build $Config $BuildDir
    if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) { throw 'ninja not found on the path.' }

    $utility = @('all', 'clean', 'help', 'edit_cache', 'rebuild_cache', 'install',
                 'list_install_components', 'test')
    $targets = & ninja -C $BuildDir -t targets all |
        ForEach-Object { if ($_ -match '^([^/\\:\s]+): phony$') { $Matches[1] } } |
        Where-Object { $_ -notin $utility -and $_ -notlike 'cmake_*' } |
        Where-Object { $_ -notmatch '\.(exe|dll|lib|pdb|txt)$' } |
        Where-Object { $IncludeInternal -or ($_ -notmatch '\.objects(\.|$)' -and $_ -ne 'engine.interfaces') } |
        Sort-Object -Unique
    if ($LASTEXITCODE -ne 0) { throw "ninja -t targets failed with exit code $LASTEXITCODE" }
    return @($targets)
}

function Show-Targets([string]$Filter) {
    $targets = Get-Targets -IncludeInternal:$All
    if ($Filter) { $targets = @($targets | Where-Object { $_ -like "*$Filter*" }) }
    if ($targets.Count -eq 0) { Write-Host 'No matching targets.'; return }

    Write-Host "Targets ($Config):" -ForegroundColor Cyan
    $targets | ForEach-Object { Write-Host "  $_" }
    Write-Host ''
    Write-Host 'Build one with: nox build <target>   (several: nox build a b c)' -ForegroundColor DarkGray
}

# Rejects names that aren't real targets before anything is cleaned or built.
# Ninja would accept file aliases like CMakeCache.txt and silently do nothing.
function Assert-Targets([string[]]$Targets) {
    if ($Targets.Count -eq 0) { return }
    $valid = Get-Targets -IncludeInternal
    $unknown = @($Targets | Where-Object { $_ -notin $valid })
    if ($unknown.Count -gt 0) {
        throw "Unknown target(s): $($unknown -join ', '). Run 'nox targets' to list them."
    }
}

function Invoke-Build([string[]]$Targets, [switch]$Clean) {
    Initialize-Build $Config $BuildDir
    Assert-Targets $Targets

    # A build preset always means the sample's folder
    $buildArgs = if ($OwnGame) { @('--build', $BuildDir) } else { @('--build', '--preset', $Config) }
    if ($Clean) {
        if ($Targets.Count -gt 0) {
            # Clean only these targets and the files built for them. CMake's
            # --clean-first would run the global clean and wipe every target.
            Invoke-Native ninja (@('-C', $BuildDir, '-t', 'clean') + $Targets)
        } else {
            $buildArgs += '--clean-first'
        }
    }
    if ($Targets.Count -gt 0) { $buildArgs += @('--target') + $Targets }
    Invoke-Native cmake $buildArgs
}

# Writes the CMake target graph to $DotFile and renders it to $SvgFile.
# Re-runs configure on the existing build folder with --graphviz; the cache
# is reused, so this is fast and doesn't touch the build itself.
# Filtering lives in CMakeGraphVizOptions.cmake (project root).
function Invoke-Graph([string]$Dot) {
    Initialize-Build $Config $BuildDir
    New-Item -ItemType Directory -Force -Path $GraphDir | Out-Null
    Invoke-Native cmake @('-S', $Root, '-B', $BuildDir, "--graphviz=$DotFile")
    Invoke-Native $Dot @('-Tsvg', $DotFile, '-o', $SvgFile)
}

# doctest filter arguments shared by test, soak and asan:
#   [pattern]    -> --test-case=<pattern>
#   -Suite <s>   -> --test-suite=<s>
#   -ListSuites  -> --list-test-suites (lists, runs nothing)
function Get-TestArgs([string[]]$Extra) {
    if ($ListSuites) { return @('--list-test-suites') }
    $testArgs = @() + $Extra
    if ($Suite)          { $testArgs += "--test-suite=$Suite" }
    if ($Args_.Count -gt 0) { $testArgs += "--test-case=$($Args_[0])" }
    return $testArgs
}

# Runs an exe from the bin folder, so DLLs and assets/ resolve like in CI
function Invoke-FromBin([string]$Exe, [string[]]$Arguments) {
    Push-Location $BinDir
    try { Invoke-Native (Join-Path $BinDir $Exe) $Arguments }
    finally { Pop-Location }
}

# Starts nox_game.exe from a folder (bin or a package). The exit code is
# passed on, so 'nox game --frames 120' works as a smoke test. -ViewMode is
# added as --view-mode (nox_game.exe checks the name too).
function Start-Game([string]$Dir, [string[]]$Arguments) {
    $exe = Join-Path $Dir 'nox_game.exe'
    if (-not (Test-Path $exe)) { throw "nox_game.exe not found in $Dir" }
    if ($ViewMode) { $Arguments = @($Arguments) + @('--view-mode', $ViewMode) }
    Push-Location $Dir
    try { Invoke-Native $exe $Arguments }
    finally { Pop-Location }
}

# Starts editor.exe from a folder (an engine package). The editor finds the
# project next to itself (EditorPaths), so this is exactly what a user gets.
function Start-Editor([string]$Dir, [string[]]$Arguments) {
    $exe = Join-Path $Dir 'editor.exe'
    if (-not (Test-Path $exe)) { throw "editor.exe not found in $Dir" }
    Push-Location $Dir
    try { & $exe @Arguments }
    finally { Pop-Location }
}

function Invoke-Cook {
    Invoke-Native (Join-Path $BinDir 'engine.cooker.exe') @('--all', (Join-Path $GameRoot 'assets'), (Join-Path $BinDir 'assets'))
}

# Games outside the repository (cmake\game_dir.cmake, nox_add_game) aren't touched
# by the other tests: those only use the sample. This copies the tiny game in
# tests\separate_game to the temp folder, packages it like any other game and
# runs it for a second. Without a D3D12 device it packages but can't run.
function Invoke-TestGame {
    # Always the same folder: the build folder belongs to it, so a second run is quick
    $dir = Join-Path ([System.IO.Path]::GetTempPath()) 'NoxTestGame'
    if (Test-Path -LiteralPath $dir) { Remove-Item -Recurse -Force -LiteralPath $dir }
    Copy-Item -Recurse (Join-Path $Root 'tests\separate_game') $dir

    & $PSCommandPath package -GameDir $dir -Config $Config
    if ($LASTEXITCODE -ne 0) { throw 'The separate game does not build or package - see above.' }

    # Its build folder must not be able to make an engine release: that would
    # hold somebody's own game (editor\CMakeLists.txt)
    $build = Join-Path $Root "build\NoxTestGame-$Folder"
    if (Select-String -Path (Join-Path $build 'build.ninja') -Pattern '^build engine\.(package|tests):' -Quiet) {
        throw 'The build of a separate game has engine.package or engine.tests. Only the sample may have those.'
    }

    $package = Join-Path $build 'package\game'
    Push-Location $package
    try {
        & (Join-Path $package 'nox_game.exe') --frames 60 --log-file
        $exit = $LASTEXITCODE
    }
    finally { Pop-Location }

    $log = Get-Content (Join-Path $package 'logs\nox_game.log') -Raw
    if ($exit -ne 0 -and $log -match 'Failed to init renderer|Failed to open window') {
        Write-Host 'Separate game: built and packaged. Not run: no D3D12 device or desktop here.' -ForegroundColor Yellow
        return
    }
    if ($exit -ne 0) { throw "The separate game stopped with exit code $exit." }
    # tests\separate_game\src\test_game.cpp prints this when its component is in its scene
    if ($log -notmatch 'Separate game: everything is there') {
        throw 'The separate game ran, but without its own game.dll, component or scene.'
    }
    Write-Host 'Separate game: built, packaged and run.' -ForegroundColor Green
}

# Pre-push checks that CI also runs, without building. Returns the number of
# problems found (0 = ready to push).
#   Test names: TEST_CASE / TEST_SUITE / SUBCASE / TEST_CASE_FIXTURE names must
#   be ASCII and must not contain ';' - CTest splits its test list on ';', and
#   the CI job rejects them.
function Invoke-Check {
    $problems = 0
    $pattern  = '\b(TEST_CASE|TEST_SUITE|SUBCASE|TEST_CASE_FIXTURE)\s*\(\s*(?:[A-Za-z_]\w*\s*,\s*)?"((?:[^"\\]|\\.)*)"'

    Write-Host 'Checking test names...' -ForegroundColor Cyan
    $files = Get-ChildItem -Path (Join-Path $Root 'tests') -Recurse -Include *.cpp, *.hpp
    foreach ($file in $files) {
        $lineNumber = 0
        # Read as UTF-8 so a non-ASCII character is seen as one, whatever the console code page
        foreach ($line in [System.IO.File]::ReadAllLines($file.FullName, [System.Text.Encoding]::UTF8)) {
            $lineNumber++
            foreach ($match in [regex]::Matches($line, $pattern)) {
                $name    = $match.Groups[2].Value
                $reasons = @()
                if ($name.Contains(';'))          { $reasons += "contains ';'" }
                if ($name -match '[^\x00-\x7F]') { $reasons += 'not ASCII' }
                if ($reasons.Count -eq 0) { continue }

                $problems++
                $relative = $file.FullName.Substring($Root.Length + 1)
                Write-Host "  ${relative}:${lineNumber}: $($match.Groups[1].Value) `"$name`" - $($reasons -join ', ')" -ForegroundColor Yellow
            }
        }
    }

    if ($problems -eq 0) { Write-Host 'Test names: OK' -ForegroundColor Green }
    else { Write-Host "Test names: $problems problem(s). Names must be ASCII and must not contain ';'." -ForegroundColor Red }
    return $problems
}

function Show-Help {
    Write-Host @"
Usage: .\nox.ps1 <command> [args] [-Config debug|release] [-GameDir <folder>]

  configure          Configure the preset (cmake --preset)
  build [targets]    Build everything, or only the given targets
  rebuild [targets]  Clean, then build everything (or only the given targets)
  targets [filter]   List buildable targets (filter: substring, e.g. "engine";
                     -All also shows internal object/interface libraries)
  run                Build the editor and start it
  game [args]        Build the standalone runtime and start it from bin
                     (assets cooked, scenes copied by the build). Args go to
                     nox_game.exe: --scene <path>, --frames <n>, --debug-draw,
                     --view-mode <mode>, --stats, --plugins, --log-file
                       -ViewMode <m> the same: lit, unlit, lighting-only, normals
  package [-Run]     Package the game into build\<Config>\package\game (what
                     you ship); -Run starts the game from there, args as for
                     'game' (use -Config release to run it on another PC)
  package -Engine    Package the engine into build\<Config>\package\engine:
                     editor, runtime, cooker, DLLs and the sample project, runs
                     without the repo; -Run starts the editor from there
                     ('--engine' works too)
  cook               Cook all game assets into bin\assets
  test [pattern]     Build + run engine.tests
                       pattern       only matching test cases, e.g. "*magic*"
                       -Suite <s>    only matching test suites, e.g. MeshLoader or "Asset*"
                       -ListSuites   list the test suites instead of running
                     (soak and asan take the same filters)
  test-game          Build, package and run a tiny game outside the repo, to check
                     that Nox still works for more than its sample. The first
                     time builds the engine again
  ctest              Build + run CTest exactly as CI does (soak excluded)
  soak               Build + run the soak tests
  asan               Build + run the ASan allocator tests
  analyze            Clean /analyze build, list unique warnings (exit 1 if any)
  check              Pre-push checks CI also runs, no build needed: test names
                     must be ASCII without ';' (exit 1 if any problem)
  docs [-Open]       Generate the Doxygen API docs into build\<Config>\docs,
                     including the module graph page, and report the warning
                     count; -Open opens them in the browser
  graph [-Open]      Render the CMake target dependency graph to
                     build\<Config>\graph\nox_modules.svg; -Open opens it
  ci                 Check, build, cook, ctest and test-game: run it before a push
  clean              Delete build\<Config>

Default config: debug

A game in its own folder: configure, build, rebuild, targets, run, game,
package, cook and clean work for the game whose folder you are in, or for
-GameDir <folder>. It is built in build\<game>-<Config>. The other commands are
for Nox itself: run them from the Nox folder.
"@
}

# ── Commands ───────────────────────────────────────────────────────────────
Push-Location $Root
try {
    if ($OwnGame -and $Command -ne 'help') {
        $gameCommands = @('configure', 'build', 'rebuild', 'targets', 'run', 'game', 'package', 'cook', 'clean')
        if ($Command -notin $gameCommands) {
            throw "'nox $Command' is for Nox itself, not for the game in $OwnGame. Run it from $Root."
        }
        Write-Host "Game: $OwnGame" -ForegroundColor Cyan
    }

    if ($Command -notin @('help', 'clean', 'check')) { Initialize-Msvc }

    switch ($Command) {
        'help'      { Show-Help }

        'configure' { Invoke-Configure $Config }

        'build'     { Invoke-Build $Args_ }

        # --clean-first: clean the targets' outputs, keep the CMake cache.
        # For a stale cache or a toolchain change use 'clean' + 'build' instead.
        'rebuild'   { Invoke-Build $Args_ -Clean }

        'targets'   { Show-Targets ($Args_ | Select-Object -First 1) }

        'run' {
            Invoke-Build @('editor')
            Push-Location $BinDir
            try { & (Join-Path $BinDir 'editor.exe') @Args_ }
            finally { Pop-Location }
        }

        # game.runtime's post-build step cooks the assets and copies scenes +
        # project.noxproject into bin, so nox_game.exe runs straight from there.
        # game.dll is built too: the runtime loads it but doesn't link it.
        'game' {
            Invoke-Build @('game.runtime', 'game')
            Start-Game $BinDir $Args_
        }

        'package' {
            # '--engine' (or '-engine' typed after other args) lands in $Args_
            $rest = @($Args_ | Where-Object { $_ -notin @('--engine', '-engine') })
            $engineWanted = $Engine -or ($rest.Count -ne $Args_.Count)

            if ($engineWanted -and $OwnGame) {
                throw "An engine package holds the sample project, never another game. Run 'nox package -Engine' from $Root."
            }
            if ($engineWanted) {
                Invoke-Build @('engine.package')
                Write-Host "Engine package: $EnginePackageDir" -ForegroundColor Green
                if ($Run) { Start-Editor $EnginePackageDir $rest }
            } else {
                Invoke-Build @('game.package')
                Write-Host "Game package: $GamePackageDir" -ForegroundColor Green
                if ($Run) { Start-Game $GamePackageDir $rest }
            }
        }

        'cook' {
            Invoke-Build @('engine.cooker')
            Invoke-Cook
        }

        'test' {
            Invoke-Build @('engine.tests')
            Invoke-FromBin 'engine.tests.exe' (Get-TestArgs @())
        }

        'test-game' { Invoke-TestGame }

        'ctest' {
            Invoke-Build @()
            Invoke-Native ctest @('--test-dir', $BuildDir, '--output-on-failure', '-j1', '--exclude-regex', 'engine\.soak')
        }

        'soak' {
            Invoke-Build @('engine.soak', 'engine.renderer', 'engine.physics', 'engine.audio', 'engine.scripting', 'engine.scene', 'game')
            Invoke-FromBin 'engine.soak.exe' (Get-TestArgs @('--reporters=console', '--duration=true'))
        }

        'asan' {
            Invoke-Build @('engine.asan')
            Invoke-FromBin 'engine.asan.exe' (Get-TestArgs @('--reporters=console', '--duration=true'))
        }

        'analyze' {
            $analyzeDir = Join-Path $Root 'build\Analyze'
            Initialize-Build 'analyze' $analyzeDir
            $log = Join-Path $analyzeDir 'analyze.log'

            # --clean-first: Ninja only prints warnings for files it recompiles
            Write-Host '> cmake --build --preset analyze --clean-first' -ForegroundColor DarkGray
            # 'Continue' here: Windows PowerShell 5.1 turns redirected stderr lines
            # into errors, which 'Stop' would make fatal
            $ErrorActionPreference = 'Continue'
            cmake --build --preset analyze --clean-first 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath $log
            $buildExit = $LASTEXITCODE
            $ErrorActionPreference = 'Stop'

            # A header warning repeats once per .cpp - keep unique lines
            $warnings = @(Select-String -Path $log -Pattern 'warning C(6|26|28|33)\d{3}' |
                          ForEach-Object { $_.Line.Trim() } | Sort-Object -Unique)

            Write-Host ''
            if ($warnings.Count -eq 0) {
                Write-Host 'Static analysis: 0 warnings' -ForegroundColor Green
            } else {
                Write-Host "Static analysis: $($warnings.Count) unique warning(s)" -ForegroundColor Yellow
                $warnings | ForEach-Object { Write-Host "  $_" }
            }
            Write-Host "Full log: $log" -ForegroundColor DarkGray

            if ($buildExit -ne 0) { throw "Analyze build failed with exit code $buildExit" }
            if ($warnings.Count -gt 0) { exit 1 }
        }

        'check' {
            if ((Invoke-Check) -gt 0) { exit 1 }
        }

        # engine.docs only exists when Doxygen was found at configure time
        # (cmake/docs.cmake), and CMake calls doxygen by its full path, so no
        # PATH check is needed here. The module graph is regenerated first so
        # docs/modules.md embeds the current nox.dot; without Graphviz that
        # page is skipped. Warnings are reported but don't fail the command
        # yet - same path as analyze: warn first, block at zero.
        'docs' {
            if ('engine.docs' -notin (Get-Targets -IncludeInternal)) {
                throw "Target engine.docs missing - Doxygen wasn't found when CMake configured. Install it (winget install DimitriVanHeesch.Doxygen), run 'nox configure', then 'nox docs' again."
            }

            $dot = Find-Tool 'dot' $DotFallbacks '' -Optional
            if ($dot) {
                Invoke-Graph $dot
            } else {
                Write-Host 'Graphviz not found - module graph page skipped (winget install Graphviz.Graphviz)' -ForegroundColor Yellow
            }

            Invoke-Build @('engine.docs')

            $log   = Join-Path $DocsDir 'doxygen_warnings.txt'
            $index = Join-Path $DocsDir 'html\index.html'

            $warnings = @()
            if (Test-Path $log) {
                $warnings = @(Get-Content $log | Where-Object { $_ -match 'warning:' })
            }

            Write-Host ''
            if ($warnings.Count -eq 0) {
                Write-Host 'Doxygen: 0 warnings' -ForegroundColor Green
            } else {
                Write-Host "Doxygen: $($warnings.Count) warning(s)" -ForegroundColor Yellow
                Write-Host "Full log: $log" -ForegroundColor DarkGray
            }
            Write-Host "Docs: $index" -ForegroundColor Green

            if ($Open) { Start-Process $index }
        }

        'graph' {
            $dot = Find-Tool 'dot' $DotFallbacks 'winget install Graphviz.Graphviz'
            Invoke-Graph $dot

            Write-Host "Module graph: $SvgFile" -ForegroundColor Green
            if ($Open) { Start-Process $SvgFile }
        }

        'ci' {
            # The cheap checks first: no point building for minutes to fail on a name
            if ((Invoke-Check) -gt 0) { throw 'Pre-push checks failed - see above.' }
            Invoke-Build @()
            Invoke-Cook
            Invoke-Native ctest @('--test-dir', $BuildDir, '--output-on-failure', '-j1', '--exclude-regex', 'engine\.soak')
            Invoke-TestGame
            Write-Host 'Local CI run passed.' -ForegroundColor Green
        }

        'clean' {
            if (Test-Path $BuildDir) {
                Remove-Item -Recurse -Force $BuildDir
                Write-Host "Removed $BuildDir"
            } else {
                Write-Host "Nothing to clean ($BuildDir doesn't exist)"
            }
        }
    }
}
catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
finally {
    Pop-Location
}