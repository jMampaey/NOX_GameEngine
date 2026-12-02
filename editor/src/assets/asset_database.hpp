#pragma once

#include "asset_scanner.hpp"
#include "asset_events.hpp"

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
// (Decision 7). After that the database follows the watcher through the
// asset events (Subscribe): ADDED inserts, MOVED updates the path, REMOVED
// erases.
//
// Sub-asset labels (glTF import, E6): a record's label comes from its
// model's .meta. Scan gets it from the scanner; the events carry no label, so
// for a sub-asset that is ADDED or UPDATED (re-imported) the database reads
// it from the .meta itself (a small file, read on the main thread). Only
// reading: the watcher stays the only writer.
//
// Extracted materials (E4): which model and material key each .noxmat in a
// model's "materialRemap" was extracted from, read from the model .meta files
// the same way (at Scan, and when a model or one of its sub-assets is added,
// updated or moved) — the Materials panel's "Extracted from X.glb".
//
// Main thread only.

class AssetDatabase {
public:
    // Scans sourceRoot (recursively). cookedDir is where cooked files live;
    // Scan itself never cooks — the watcher does that. Replaces the previous
    // table and warnings. Returns false if sourceRoot can't be scanned.
    bool Scan(const char* sourceRoot, const char* cookedDir);

    // Follow the watcher's events on bus. Unsubscribe (or destruction) stops it.
    void Subscribe(EventBus* bus);
    void Unsubscribe();

    ~AssetDatabase() { Unsubscribe(); }
    AssetDatabase() = default;
    AssetDatabase(const AssetDatabase&)            = delete; // the bus holds a pointer to this
    AssetDatabase& operator=(const AssetDatabase&) = delete;

    // What the event callbacks do — public so tests can apply events directly
    void Apply(const AssetAddedEvent& event);
    void Apply(const AssetMovedEvent& event);
    void Apply(const AssetRemovedEvent& event);
    void Apply(const AssetUpdatedEvent& event); // a sub-asset's label may have changed

    [[nodiscard]] const AssetRecord* Find(AssetID id) const;

    // Lookup by source path relative to the scanned root ("props/crate.obj").
    // Case-insensitive, accepts '\' or '/'. For tooling (Assets panel, CLI
    // style lookups) only — never for gameplay, which must use AssetID.
    [[nodiscard]] const AssetRecord* FindBySourcePath(const char* relativePath) const;

    // Visits every asset of one type as fn(const AssetRecord&)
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

    // File name without folders or extension: "props/crate.obj" → "crate".
    // A sub-asset: "<model> / <part>" (SubAssetName), e.g. "crate / Lid".
    [[nodiscard]] static std::string DisplayName(const AssetRecord& record);

    // Where an extracted material came from (E4); nullptr for any other asset
    struct MaterialOrigin {
        std::string model; // the model's source path ("props/crate.glb")
        std::string key;   // its material's key ("material:Wood")
    };
    [[nodiscard]] const MaterialOrigin* ExtractedFrom(AssetID material) const;
    // True if the model's material with this key is extracted (remapped)
    [[nodiscard]] bool IsExtracted(const std::string& model, const std::string& key) const;

    // The part of a sub-asset's name after its model's: its label if it has
    // one ("Wood · normal"), else its key without the kind ("mesh:Lid" →
    // "Lid", "texture#3" → "texture 3"). "" for a record that isn't a sub-asset.
    [[nodiscard]] static std::string SubAssetName(const AssetRecord& record);

private:
    static void OnAdded(const void* data, void* user);
    static void OnMoved(const void* data, void* user);
    static void OnRemoved(const void* data, void* user);
    static void OnUpdated(const void* data, void* user);

    // A sub-asset's label from its model's .meta ("" if none, or unreadable)
    [[nodiscard]] std::string ReadLabel(const std::string& sourcePath) const;

    // Re-reads a model's material remap into m_extracted (drops it if the
    // model is gone or its .meta can't be read)
    void RefreshExtracted(const std::string& modelPath);
    void ForgetExtracted(const std::string& modelPath);

    AssetTable               m_table;
    std::vector<std::string> m_warnings;
    std::string              m_sourceRoot; // from Scan; empty: labels and remaps aren't read
    std::vector<std::pair<AssetID, MaterialOrigin>> m_extracted;
    EventBus*                m_bus = nullptr;
};