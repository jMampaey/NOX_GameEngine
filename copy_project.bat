@echo off
setlocal EnableDelayedExpansion

:: ============================================================
::  copy_project.bat
::  Flat-copies source files into one folder for uploading to a
::  Claude Project. The relative path is encoded in the name:
::    engine/audio/CMakeLists.txt -> engine__audio__CMakeLists.txt
::
::  File list comes from git, so .gitignore is respected.
::  Build output is excluded explicitly as well (EXCLUDES below),
::  so it never ends up in the export even if .gitignore misses it.
::  Usage: copy_project.bat [output_dir]
::  Default output: .\project_export
:: ============================================================

cd /d "%~dp0"

if "%~1"=="" (
    set "OUTPUT_DIR=%~dp0project_export"
) else (
    set "OUTPUT_DIR=%~1"
)

set "EXTS=.cpp .hpp .h .c .cmake .md .txt .json .hlsl"

:: Folders that are never source (git pathspecs, relative to the repo root)
set EXCLUDES=":(exclude)build" ":(exclude)out" ":(exclude)cmake-build-*" ":(exclude)project_export" ":(exclude)vcpkg_installed" ":(exclude).vs" ":(exclude).idea"

git rev-parse --is-inside-work-tree >nul 2>&1
if errorlevel 1 (
    echo This script must be inside the git repo.
    pause
    exit /b 1
)

:: Start from an empty export so deleted/renamed sources don't linger
if exist "%OUTPUT_DIR%" (
    del /q "%OUTPUT_DIR%\*" >nul 2>&1
) else (
    mkdir "%OUTPUT_DIR%"
)

set COUNT=0

:: Tracked files + new files that aren't ignored yet
for /f "usebackq delims=" %%F in (`git -c core.quotepath^=off ls-files --cached --others --exclude-standard -- . %EXCLUDES%`) do (
    set "KEEP=0"
    for %%E in (%EXTS%) do (
        if /I "%%~xF"=="%%E" set "KEEP=1"
    )

    if "!KEEP!"=="1" if exist "%%F" (
        set "REL=%%F"
        set "FLAT=!REL:/=__!"
        set "SRC=!REL:/=\!"
        copy /Y "!SRC!" "%OUTPUT_DIR%\!FLAT!" >nul
        echo [OK] !FLAT!
        set /a COUNT+=1
    )
)

echo.
echo Done. Copied %COUNT% files to %OUTPUT_DIR%
echo.
pause
endlocal