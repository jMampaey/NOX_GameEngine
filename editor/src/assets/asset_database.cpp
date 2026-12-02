#include "asset_database.hpp"
#include "model_meta.hpp"
#include "log.hpp"

#include <cstring>
#include <filesystem>
#include <system_error>

bool AssetDatabase::Scan(const char* sourceRoot, const char* cookedDir) {
    m_table.clear();
    m_warnings.clear();
    m_sourceRoot.clear();
    if (!sourceRoot || !cookedDir) return false;

    std::error_code error;
    if (!std::filesystem::is_directory(sourceRoot, error)) {
        m_warnings.push_back(std::string("source folder '") + sourceRoot + "' does not exist");
        return false;
    }
    m_sourceRoot = sourceRoot;

    const AssetScanner scanner(sourceRoot, cookedDir);
    AssetScanResult result = scanner.Scan(m_table);
    m_warnings = std::move(result.warnings);
    for (const std::string& warning : m_warnings) Log::Warning("[AssetDatabase] {}", warning);

    m_extracted.clear();
    for (const AssetRecord& record : m_table)
        if (record.type == AssetType::Model) RefreshExtracted(record.sourcePath);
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
    m_bus->Subscribe(EVENT_ASSET_UPDATED, OnUpdated, this);
}

void AssetDatabase::Unsubscribe() {
    if (!m_bus) return;
    m_bus->Unsubscribe(EVENT_ASSET_ADDED,   OnAdded);
    m_bus->Unsubscribe(EVENT_ASSET_MOVED,   OnMoved);
    m_bus->Unsubscribe(EVENT_ASSET_REMOVED, OnRemoved);
    m_bus->Unsubscribe(EVENT_ASSET_UPDATED, OnUpdated);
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
void AssetDatabase::OnUpdated(const void* data, void* user) {
    static_cast<AssetDatabase*>(user)->Apply(*static_cast<const AssetUpdatedEvent*>(data));
}

void AssetDatabase::Apply(const AssetAddedEvent& event) {
    if (AssetRecord* existing = FindRecord(m_table, event.id)) {
        existing->type       = event.type; // already known (e.g. a replayed event): just refresh
        existing->sourcePath = event.sourcePath;
        existing->label      = ReadLabel(existing->sourcePath);
    } else {
        m_table.push_back({event.id, event.type, event.sourcePath, ReadLabel(event.sourcePath)});
    }
    if (event.type == AssetType::Model || SplitSubAssetPath(event.sourcePath, nullptr, nullptr))
        RefreshExtracted(SourceFileOf(event.sourcePath));
}

void AssetDatabase::Apply(const AssetMovedEvent& event) {
    if (AssetRecord* record = FindRecord(m_table, event.id)) {
        if (record->type == AssetType::Model) ForgetExtracted(record->sourcePath);
        record->sourcePath = event.newSourcePath; // a move doesn't change a label
        if (record->type == AssetType::Model) RefreshExtracted(record->sourcePath);
        return;
    }
    // unknown until now: treat as added
    m_table.push_back({event.id, event.type, event.newSourcePath, ReadLabel(event.newSourcePath)});
}

void AssetDatabase::Apply(const AssetRemovedEvent& event) {
    if (event.type == AssetType::Model) ForgetExtracted(event.sourcePath);
    std::erase_if(m_extracted, [&](const auto& entry) { return entry.first == event.id; });
    std::erase_if(m_table, [&](const AssetRecord& record) { return record.id == event.id; });
}

void AssetDatabase::Apply(const AssetUpdatedEvent& event) {
    // A re-imported model rewrites its sub-assets' labels (a renamed material)
    // (and its remap: Extract Materials and Use embedded change the .meta,
    // which re-cooks the model's sub-assets)
    if (AssetRecord* record = FindRecord(m_table, event.id); record && SplitSubAssetPath(record->sourcePath, nullptr, nullptr)) {
        record->label = ReadLabel(record->sourcePath);
        RefreshExtracted(SourceFileOf(record->sourcePath));
    }
}

void AssetDatabase::ForgetExtracted(const std::string& modelPath) {
    std::erase_if(m_extracted, [&](const auto& entry) { return entry.second.model == modelPath; });
}

void AssetDatabase::RefreshExtracted(const std::string& modelPath) {
    ForgetExtracted(modelPath);
    if (m_sourceRoot.empty()) return;
    ModelMetaData data;
    const std::string meta = m_sourceRoot + "/" + modelPath + ".meta";
    if (ReadModelMeta(meta.c_str(), &data) != SubAssetReadResult::Ok) return;
    for (const MaterialRef& ref : data.materialRemap) m_extracted.push_back({ref.id, {modelPath, ref.key}});
}

bool AssetDatabase::IsExtracted(const std::string& model, const std::string& key) const {
    for (const auto& entry : m_extracted)
        if (entry.second.model == model && entry.second.key == key) return true;
    return false;
}

const AssetDatabase::MaterialOrigin* AssetDatabase::ExtractedFrom(const AssetID material) const {
    for (const auto& [id, origin] : m_extracted)
        if (id == material) return &origin;
    return nullptr;
}

std::string AssetDatabase::ReadLabel(const std::string& sourcePath) const {
    std::string file, key;
    if (m_sourceRoot.empty() || !SplitSubAssetPath(sourcePath, &file, &key)) return {};
    ModelMetaData data;
    const std::string meta = m_sourceRoot + "/" + file + ".meta";
    if (ReadModelMeta(meta.c_str(), &data) != SubAssetReadResult::Ok) return {};
    const SubAssetEntry* entry = data.Find(key);
    return entry ? entry->label : std::string();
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

std::string AssetDatabase::SubAssetName(const AssetRecord& record) {
    std::string key;
    if (!SplitSubAssetPath(record.sourcePath, nullptr, &key)) return {};
    if (!record.label.empty()) return record.label;

    // "mesh:Lid" → "Lid"; "texture#3" → "texture 3"
    const size_t colon = key.find(':');
    const size_t hash  = key.find('#');
    if (colon != std::string::npos && (hash == std::string::npos || colon < hash)) return key.substr(colon + 1);
    if (hash != std::string::npos) return key.substr(0, hash) + " " + key.substr(hash + 1);
    return key;
}

std::string AssetDatabase::DisplayName(const AssetRecord& record) {
    // A sub-asset: "<model> / <name>", e.g. "crate / Lid" ("crate / mesh 1"
    // for an unnamed mesh), so meshes from different models can be told apart
    const std::string file = SourceFileOf(record.sourcePath);

    const size_t slash = file.find_last_of('/');
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot   = file.find_last_of('.');
    const size_t end   = (dot == std::string::npos || dot < start) ? file.size() : dot;
    std::string  name  = file.substr(start, end - start);
    if (file == record.sourcePath) return name;
    return name + " / " + SubAssetName(record);
}