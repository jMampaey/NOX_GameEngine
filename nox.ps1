<#
.SYNOPSIS
    Nox build helper — short commands for building, running, testing and analysing.

.EXAMPLE
    .\nox.ps1 build                 # configure if needed, build everything (Debug)
    .\nox.ps1 build game            # build one or more targets
    .\nox.ps1 rebuild               # clean + build everything (or given targets)
    .\nox.ps1 run                   # build + start the editor
    .\nox.ps1 targets               # list every buildable target
    .\nox.ps1 test                  # build + run engine.tests
    .\nox.ps1 test "*wrong magic*"  # only matching test cases
    .\nox.ps1 test -Suite MeshLoader  # only one test suite (wildcards allowed)
    .\nox.ps1 analyze               # clean /analyze build + unique warning list
    .\nox.ps1 build -Config release
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [ValidateSet('help', 'configure', 'build', 'rebuild', 'targets', 'run', 'cook', 'test', 'ctest', 'soak', 'asan', 'analyze', 'ci', 'clean')]
    [string]$Command = 'help',

    [Parameter(Position = 1, ValueFromRemainingArguments = $true)]
    [string[]]$Args_ = @(),

    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',

    # targets: also list internal object/interface libraries
    [switch]$All,

    # test / soak / asan: only run test suites matching this doctest pattern
    [string]$Suite,

    # test / soak / asan: list test suites instead of running them
    [switch]$ListSuites
)

$ErrorActionPreference = 'Stop'

# ── Paths ──────────────────────────────────────────────────────────────────
$Root      = $PSScriptRoot
$Folder    = if ($Config -eq 'release') { 'Release' } else { 'Debug' }
$BuildDir  = Join-Path $Root "build\$Folder"
$BinDir    = Join-Path $BuildDir 'bin'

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
    if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found — is Visual Studio installed?' }

    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'No Visual Studio install with the C++ x64 tools found.' }

    Import-Module (Join-Path $vsPath 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vsPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
    Write-Host "MSVC environment loaded from $vsPath" -ForegroundColor DarkGray
}

function Invoke-Configure([string]$Preset) {
    if (-not $env:VCPKG_ROOT) { throw 'VCPKG_ROOT is not set (setx VCPKG_ROOT "C:\vcpkg", then open a new terminal).' }
    Invoke-Native cmake @('--preset', $Preset)
}

# Configures only when the build folder doesn't exist yet; CMake re-runs
# itself on build when a CMakeLists.txt changes.
function Initialize-Build([string]$Preset, [string]$Dir) {
    if (-not (Test-Path (Join-Path $Dir 'CMakeCache.txt'))) { Invoke-Configure $Preset }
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

    $buildArgs = @('--build', '--preset', $Config)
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

function Invoke-Cook {
    Invoke-Native (Join-Path $BinDir 'engine.cooker.exe') @('--all', (Join-Path $Root 'game\assets'), (Join-Path $BinDir 'assets'))
}

function Show-Help {
    Write-Host @"
Usage: .\nox.ps1 <command> [args] [-Config debug|release]

  configure          Configure the preset (cmake --preset)
  build [targets]    Build everything, or only the given targets
  rebuild [targets]  Clean, then build everything (or only the given targets)
  targets [filter]   List buildable targets (filter: substring, e.g. "engine";
                     -All also shows internal object/interface libraries)
  run                Build the editor and start it
  cook               Cook all game assets into bin\assets
  test [pattern]     Build + run engine.tests
                       pattern       only matching test cases, e.g. "*magic*"
                       -Suite <s>    only matching test suites, e.g. MeshLoader or "Asset*"
                       -ListSuites   list the test suites instead of running
                     (soak and asan take the same filters)
  ctest              Build + run CTest exactly as CI does (soak excluded)
  soak               Build + run the soak tests
  asan               Build + run the ASan allocator tests
  analyze            Clean /analyze build, list unique warnings (exit 1 if any)
  ci                 Build, cook and ctest — the push/PR job, locally
  clean              Delete build\<Config>

Default config: debug
"@
}

# ── Commands ───────────────────────────────────────────────────────────────
Push-Location $Root
try {
    if ($Command -ne 'help' -and $Command -ne 'clean') { Initialize-Msvc }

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

        'cook' {
            Invoke-Build @('engine.cooker')
            Invoke-Cook
        }

        'test' {
            Invoke-Build @('engine.tests')
            Invoke-FromBin 'engine.tests.exe' (Get-TestArgs @())
        }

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

            # A header warning repeats once per .cpp — keep unique lines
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

        'ci' {
            Invoke-Build @()
            Invoke-Cook
            Invoke-Native ctest @('--test-dir', $BuildDir, '--output-on-failure', '-j1', '--exclude-regex', 'engine\.soak')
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