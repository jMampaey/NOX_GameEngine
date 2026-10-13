#include "file_utils.hpp"

#include <cstdio>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace {
    bool MoveOverExisting(const char* from, const char* to) {
#ifdef _WIN32
        // A file that was just written is often opened for a moment by
        // something else: Windows Defender scanning it, the search indexer,
        // a file watcher. While that handle is open, replacing the file fails
        // with a sharing violation or access denied. That's transient, so
        // retry for a short while (about 0.5 s in total) before giving up;
        // any other error fails at once.
        constexpr int   kAttempts = 10;
        constexpr DWORD kBaseWait = 10; // ms, grows each attempt: 10, 20, ... 90
        for (int attempt = 0; attempt < kAttempts; ++attempt) {
            if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) return true;
            const DWORD error = GetLastError();
            if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_LOCK_VIOLATION)
                return false;
            if (attempt + 1 < kAttempts) Sleep(kBaseWait * static_cast<DWORD>(attempt + 1));
        }
        return false;
#else
        return std::rename(from, to) == 0;
#endif
    }
}

bool WriteFileAtomic(const char* path, const void* data, const size_t size) {
    if (!path || path[0] == '\0' || (size > 0 && !data)) return false;

    const std::string tempPath = std::string(path) + ".tmp";

    FILE* f = nullptr;
    if (fopen_s(&f, tempPath.c_str(), "wb") != 0 || !f) return false;
    const bool written = size == 0 || fwrite(data, 1, size, f) == size;
    const bool closed  = fclose(f) == 0;

    if (!written || !closed || !MoveOverExisting(tempPath.c_str(), path)) {
        remove(tempPath.c_str());
        return false;
    }
    return true;
}

bool ReadWholeFile(const char* path, std::string* out, const size_t maxSize) {
    if (!path || !out) return false;

    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return false;

    bool ok = false;
    std::string text;
    if (fseek(f, 0, SEEK_END) == 0) {
        const long size = ftell(f);
        if (size >= 0 && static_cast<size_t>(size) <= maxSize && fseek(f, 0, SEEK_SET) == 0) {
            text.resize(static_cast<size_t>(size));
            ok = size == 0 || fread(text.data(), 1, text.size(), f) == text.size();
        }
    }
    fclose(f);

    if (ok) *out = std::move(text);
    return ok;
}