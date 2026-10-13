#pragma once

#include <cstddef>
#include <string>

/// @file
/// Small engine-wide file helpers (implemented in engine/core/src/io/).
///
/// Paths are ANSI, the same code page as every other path in the pipeline.

/// Writes data to a file atomically.
///
/// The data goes to `<path>.tmp` first and is then moved over the real file
/// with `MoveFileExA(REPLACE_EXISTING | WRITE_THROUGH)`. A crash or a full disk
/// mid-write therefore never leaves a half-written file behind: either the
/// old file or the complete new one exists. The temp file is removed on failure.
/// @param path Destination file.
/// @param data Bytes to write.
/// @param size Number of bytes.
/// @return False on any failure.
bool WriteFileAtomic(const char* path, const void* data, size_t size);

/// Reads a whole file into a string.
/// @param path     File to read.
/// @param[out] out Receives the contents; untouched on failure.
/// @param maxSize  Largest file size accepted, in bytes.
/// @return False if the file can't be opened or read, or is larger than @p maxSize.
bool ReadWholeFile(const char* path, std::string* out, size_t maxSize);