#pragma once

#include <filesystem>
#include <string>
#include <Windows.h>

// ── Test executable paths ──────────────────────────────────────────────────
// Resolve a DLL name relative to the test executable's own directory rather
// than the process working directory, which CTest may set to anything.
// Replaces three hand-written copies that walked the buffer with a pointer
// (/analyze C28199 false positive, Phase 16).

namespace TestPaths {

    // Directory of the running executable, with a trailing separator,
    // so ExeDir() + "game.dll" is a full path. Empty if it can't be determined.
    inline std::string ExeDir() {
        char buf[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameA(nullptr, buf, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return {};
        std::string dir = std::filesystem::path(buf).parent_path().string();
        dir += '\\';
        return dir;
    }

} // namespace TestPaths