#pragma once

// ── Crash handler ──────────────────────────────────────────────────────────
// Install an unhandled-exception filter that writes a minidump to
// %TEMP%/nox_crash_<timestamp>.dmp on any unhandled exception.
//
// Call once at the very start of main(), before any DLL is loaded.
void InstallCrashHandler();