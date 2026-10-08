#include "crash_handler.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <DbgHelp.h>
#include <cstdio>
#include <ctime>

// ── Crash handler ──────────────────────────────────────────────────────────
//
// Installs a Win32 unhandled-exception filter that writes a minidump to
// %TEMP%/nox_crash/nox_crash_<timestamp>.dmp on any unhandled exception
// (access violation, stack overflow, assertion failure in a DLL, GPU driver
// crash, etc.).
//
// Must be installed before any DLL is loaded so it catches crashes in
// module constructors and hot-reloaded game code as well.
//
// To open the dump: in Visual Studio → File → Open → Crash Dump, or drag
// it onto WinDbg. The dump includes full thread stacks + exception info.
//
// Link: DbgHelp.lib (added to editor CMakeLists)

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    // ── Build output directory: %TEMP%\nox_crash\ ─────────────────────────
    char tempDir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tempDir);

    char crashDir[MAX_PATH] = {};
    snprintf(crashDir, sizeof(crashDir), "%snox_crash", tempDir);
    CreateDirectoryA(crashDir, nullptr); // no-op if already exists

    // ── Build output path: nox_crash\nox_crash_<unix_timestamp>.dmp ───────
    char dumpPath[MAX_PATH] = {};
    const time_t now = time(nullptr);
    snprintf(dumpPath, sizeof(dumpPath), "%s\\nox_crash_%lld.dmp", crashDir, static_cast<long long>(now));

    // ── Write minidump ─────────────────────────────────────────────────────
    HANDLE hFile = CreateFileA(
        dumpPath,
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (hFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei = {};
        mei.ThreadId          = GetCurrentThreadId();
        mei.ExceptionPointers = ep;
        mei.ClientPointers    = FALSE;

        // MiniDumpWithDataSegs includes global/static variables in addition
        // to the thread stacks and exception record — enough to diagnose
        // most GPU crashes and access violations without a full heap dump.
        MiniDumpWriteDump(
            GetCurrentProcess(),
            GetCurrentProcessId(),
            hFile,
            static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithThreadInfo),
            &mei,
            nullptr,
            nullptr);

        CloseHandle(hFile);

        fprintf(stderr, "\n[NOX] Crash dump written to:\n  %s\n", dumpPath);
        fprintf(stderr, "[NOX] Open in Visual Studio: File -> Open -> Crash Dump\n\n");
    } else {
        fprintf(stderr, "\n[NOX] Unhandled exception — failed to write crash dump to %s\n\n", dumpPath);
    }

    // EXCEPTION_CONTINUE_SEARCH lets the default handler run (shows the
    // standard Windows crash dialog). Use EXCEPTION_EXECUTE_HANDLER to
    // terminate silently if you prefer no dialog in CI.
    return EXCEPTION_CONTINUE_SEARCH;
}

void InstallCrashHandler() {
    SetUnhandledExceptionFilter(CrashFilter);
}