#pragma once

#include <filesystem>
#include <string>
#include <vector>

// ── Recycle Bin (Phase 18, Decision 4) ─────────────────────────────────────
//
// Sends files and folders (recursively) to the Windows Recycle Bin with
// IFileOperation + FOFX_RECYCLEONDELETE — silent, no confirmation dialogs, no
// progress UI. There is no undo system in the editor, so this is what makes a
// Content Browser delete recoverable.
//
// Initialises COM on the calling thread for the duration of the call, so it
// can run on any thread (the AssetWatcher thread calls it).
//
// Returns false and fills *error (if non-null) when COM can't start, a path
// can't be resolved, or the shell reports a failed or aborted operation.
// Some paths may already be gone when it fails part-way.
bool MoveToRecycleBin(const std::vector<std::filesystem::path>& paths, std::string* error);