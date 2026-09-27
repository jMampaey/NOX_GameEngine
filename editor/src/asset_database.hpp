#pragma once

#include "asset_scanner.hpp"

#include <string>
#include <vector>

// ── AssetDatabase ──────────────────────────────────────────────────────────
//
// The editor's main-thread view of every source asset: UUID, type and source
// path (Phase 13, Step 3). Paths are display and tooling metadata only —
// gameplay and scene files refer to assets by AssetID.
//
// Scan() runs once at startup, BEFORE the AssetWatcher thread starts: it walks
// the source tree through AssetScanner, which generates missing .meta files,
// resolves duplicate UUIDs and records warnings (orphaned or broken metas).
// Snapshot() then hands the resulting table to the watcher, which owns its
// own copy from that point on and is the only writer of .meta files
// (Decision 7). Keeping the database in sync with the watcher's events after
// startup is part of Step 3b.
//
// Main thread only.

class AssetDatabase {
public:
    // Scans sourceRoot (recursively). cookedDir is where cooked files live;
    // Scan itself never cooks — the watcher does that. Replaces the previous
    // table and warnings. Returns false if sourceRoot can't be scanned.
    bool Scan(const char* sourceRoot, const char* cookedDir);

    [[nodiscard]] const AssetRecord* Find(AssetID id) const;

    // Lookup by source path relative to the scanned root ("props/crate.obj").
    // Case-insensitive, accepts '\' or '/'. For tooling (Assets panel, CLI
    // style lookups) only — never for gameplay, which must use AssetID.
    [[nodiscard]] const AssetRecord* FindBySourcePath(const char* relativePath) const;

    // Visits every asset of one type as fn(const AssetRecord&), in path order
    template<typename Fn>
    void ForEach(const AssetType type, Fn&& fn) const {
        for (const AssetRecord& record : m_table)
            if (record.type == type) fn(record);
    }

    // Warnings from the last Scan, for display at the top of the Assets panel
    [[nodiscard]] const std::vector<std::string>& Warnings() const { return m_warnings; }

    // The UUID → source path table, for AssetWatcher::Init (Decision 7)
    [[nodiscard]] const AssetTable& Snapshot() const { return m_table; }

    [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_table.size()); }

    // File name without folders or extension: "props/crate.obj" → "crate"
    [[nodiscard]] static std::string DisplayName(const AssetRecord& record);

private:
    AssetTable               m_table;
    std::vector<std::string> m_warnings;
};