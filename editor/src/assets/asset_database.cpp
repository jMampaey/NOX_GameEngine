#include "asset_database.hpp"
#include "model_meta.hpp"
#include "log.hpp"

#include <cstring>
#include <filesystem>
#include <system_error>

bool AssetDatabase::Scan(const char* sourceRoot, const char* cookedDir) {
    m_table.clear();
    m_warnings.clear();
    if (!sourceRoot || !cookedDir) return false;

    std::error_code error;
    if (!std::filesystem::is_directory(sourceRoot, error)) {
        m_warnings.push_back(std::string("source folder '") + sourceRoot + "' does not exist");
        return false;
    }

    const AssetScanner scanner(sourceRoot, cookedDir);
    AssetScanResult result = scanner.Scan(m_table);
    m_warnings = std::move(result.warnings);
    for (const std::string& warning : m_warnings) Log::Warning("[AssetDatabase] {}", warning);
    return true;
}

// ── Events ─────────────────────────────────────────────────────────────────

void AssetDatabase::Subscribe(EventBus* bus) {
    Unsubscribe();
    if (!bus) return;
    m_bus = bus;
    m_bus->Subscribe(EVENT_ASSET_ADDED,   OnAdded,   this);
    m_bus->Subscribe(EVENT_ASSET_MOVED,   OnMoved,   this);
    m_bus->Subscribe(EVENT_ASSET_REMOVED, OnRemoved, this);
}

void AssetDatabase::Unsubscribe() {
    if (!m_bus) return;
    m_bus->Unsubscribe(EVENT_ASSET_ADDED,   OnAdded);
    m_bus->Unsubscribe(EVENT_ASSET_MOVED,   OnMoved);
    m_bus->Unsubscribe(EVENT_ASSET_REMOVED, OnRemoved);
    m_bus = nullptr;
}

void AssetDatabase::OnAdded(const void* data, void* user) {
    static_cast<AssetDatabase*>(user)->Apply(*static_cast<const AssetAddedEvent*>(data));
}
void AssetDatabase::OnMoved(const void* data, void* user) {
    static_cast<AssetDatabase*>(user)->Apply(*static_cast<const AssetMovedEvent*>(data));
}
void AssetDatabase::OnRemoved(const void* data, void* user) {
    static_cast<AssetDatabase*>(user)->Apply(*static_cast<const AssetRemovedEvent*>(data));
}

void AssetDatabase::Apply(const AssetAddedEvent& event) {
    if (AssetRecord* existing = FindRecord(m_table, event.id)) {
        existing->type       = event.type; // already known (e.g. a replayed event): just refresh
        existing->sourcePath = event.sourcePath;
        return;
    }
    m_table.push_back({event.id, event.type, event.sourcePath});
}

void AssetDatabase::Apply(const AssetMovedEvent& event) {
    if (AssetRecord* record = FindRecord(m_table, event.id)) {
        record->sourcePath = event.newSourcePath;
        return;
    }
    m_table.push_back({event.id, event.type, event.newSourcePath}); // unknown until now: treat as added
}

void AssetDatabase::Apply(const AssetRemovedEvent& event) {
    std::erase_if(m_table, [&](const AssetRecord& record) { return record.id == event.id; });
}

// ── Lookups ────────────────────────────────────────────────────────────────

const AssetRecord* AssetDatabase::Find(const AssetID id) const { return FindRecord(m_table, id); }

const AssetRecord* AssetDatabase::FindBySourcePath(const char* relativePath) const {
    if (!relativePath) return nullptr;

    std::string wanted = relativePath;
    for (char& c : wanted)
        if (c == '\\') c = '/';

    for (const AssetRecord& record : m_table)
        if (_stricmp(record.sourcePath.c_str(), wanted.c_str()) == 0) return &record;
    return nullptr;
}

std::string AssetDatabase::DisplayName(const AssetRecord& record) {
    // A sub-asset: "<model> / <name>", e.g. "crate / Lid" ("crate / mesh 1"
    // for an unnamed mesh), so meshes from different models can be told apart
    std::string file = record.sourcePath;
    std::string key;
    const bool  sub = SplitSubAssetPath(record.sourcePath, &file, &key);

    const size_t slash = file.find_last_of('/');
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot   = file.find_last_of('.');
    const size_t end   = (dot == std::string::npos || dot < start) ? file.size() : dot;
    std::string  name  = file.substr(start, end - start);
    if (!sub) return name;

    std::string part = key;
    if (part.rfind("mesh:", 0) == 0) part = part.substr(5);
    else if (part.rfind("mesh#", 0) == 0) part = "mesh " + part.substr(5);
    return name + " / " + part;
}