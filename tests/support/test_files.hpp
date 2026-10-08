// tests/support/test_files.hpp
#pragma once
#include <cstdio>
#include <cstddef>

namespace TestFiles {
    // Writes `size` bytes to `path` (truncating). False if the file can't be
    // opened or the write is short.
    inline bool WriteBytes(const char* path, const void* data, size_t size) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(data, 1, size, f) == size;
        return fclose(f) == 0 && ok;
    }
    inline bool WriteText(const char* path, const char* text) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "w") != 0 || !f) return false;
        const bool ok = fputs(text, f) >= 0;
        return fclose(f) == 0 && ok;
    }
}