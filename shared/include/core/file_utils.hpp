#pragma once

#include <cstddef>
#include <string>

// ── File utilities ─────────────────────────────────────────────────────────
//
// Small, engine-wide file helpers (implemented in engine/core/src/io/).
// Paths are ANSI (the same code page as every other path in the pipeline).

// Writes data to path atomically: first to "<path>.tmp", then moved over the
// real file with MoveFileExA(REPLACE_EXISTING | WRITE_THROUGH). A crash or a
// full disk mid-write therefore never leaves a half-written file behind —
// either the old file or the complete new one exists. The temp file is
// removed on failure. Returns false on any failure.
bool WriteFileAtomic(const char* path, const void* data, size_t size);

// Reads a whole file into out. Fails (out untouched) if the file can't be
// opened or read, or is larger than maxSize bytes.
bool ReadWholeFile(const char* path, std::string* out, size_t maxSize);
