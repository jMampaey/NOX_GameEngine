@echo off
setlocal EnableDelayedExpansion

:: ============================================================
::  copy_project.bat
::  Scans all directories in the project root, skips excluded
::  ones, and flat-copies .cpp, .hpp, and CMake files into
::  the output directory.
::
::  Usage: copy_project.bat [output_dir]
::  Default output: .\project_export
:: ============================================================

set "SOURCE_DIR=%~dp0"

if "%~1"=="" (
    set "OUTPUT_DIR=%SOURCE_DIR%project_export"
) else (
    set "OUTPUT_DIR=%~1"
)

:: ---- Directories to exclude ----
set EXCLUDED=.git out build bin obj x64 x86 Debug Release CMakeFiles .vs project_export

echo Source : %SOURCE_DIR%
echo Output : %OUTPUT_DIR%
echo Excluded: %EXCLUDED%
echo.

:: Create output directory if it doesn't exist
if not exist "%OUTPUT_DIR%" (
    mkdir "%OUTPUT_DIR%"
    echo Created output directory.
    echo.
)

set COPIED=0

:: -- Copy root-level files by extension --
call :CopyExt "%SOURCE_DIR%" "*.cpp"
call :CopyExt "%SOURCE_DIR%" "*.hpp"
call :CopyExt "%SOURCE_DIR%" "*.h"
call :CopyExt "%SOURCE_DIR%" "*.c"
call :CopyExt "%SOURCE_DIR%" "*.cmake"
call :CopyExt "%SOURCE_DIR%" "*.md"
call :CopyExt "%SOURCE_DIR%" "*.txt"
call :CopyExt "%SOURCE_DIR%" "*.json"
call :CopyExt "%SOURCE_DIR%" "*.hlsl"

:: -- Walk each subdirectory in root --
for /D %%D in ("%SOURCE_DIR%*") do (
    set "DIR_NAME=%%~nxD"
    set "IS_EXCLUDED=0"

    for %%E in (%EXCLUDED%) do (
        if /I "!DIR_NAME!"=="%%E" set "IS_EXCLUDED=1"
    )

    if "!IS_EXCLUDED!"=="1" (
        echo [SKIP] !DIR_NAME!\
    ) else (
        echo [DIR]  !DIR_NAME!\
        call :CopyExtR "%%D" "*.cpp"
        call :CopyExtR "%%D" "*.hpp"
        call :CopyExtR "%%D" "*.h"
        call :CopyExtR "%%D" "*.c"
        call :CopyExtR "%%D" "*.cmake"
        call :CopyExtR "%%D" "*.md"
        call :CopyExtR "%%D" "*.txt"
        call :CopyExtR "%%D" "*.json"
        call :CopyExtR "%%D" "*.hlsl"
    )
)

echo.
echo Done. Copied: %COPIED%
echo Output: %OUTPUT_DIR%
echo.
pause
endlocal
goto :EOF

:: -------------------------------------------------------
:: :CopyExt <dir> <pattern>  — copies matching files in dir (non-recursive)
:: -------------------------------------------------------
:CopyExt
for %%F in ("%~1%~2") do (
    if /I not "%%~nxF"=="copy_project.bat" (
        copy /Y "%%F" "%OUTPUT_DIR%\%%~nxF" >nul
        echo [OK]  %%~nxF
        set /a COPIED+=1
    )
)
goto :EOF

:: -------------------------------------------------------
:: :CopyExtR <dir> <pattern> — copies matching files recursively
:: -------------------------------------------------------
:CopyExtR
for /R "%~1" %%F in (%~2) do (
    copy /Y "%%F" "%OUTPUT_DIR%\%%~nxF" >nul
    echo        %%~nxF
    set /a COPIED+=1
)
goto :EOF