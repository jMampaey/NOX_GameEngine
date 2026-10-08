#include "settings.hpp"
#include "reflected_json.hpp"
#include "file_utils.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <utility>

// ── settings.cpp (Phase 21, Step 1) ────────────────────────────────────────
// SettingsRegistry and the settings files. Field values go through
// ReflectedJson, the same code that writes scene components.

using ReflectedJson::Json;
using ReflectedJson::OrderedJson;

const char* ToString(const SettingsScope scope) {
    switch (scope) {
        case SettingsScope::User:        return "user";
        case SettingsScope::Project:     return "project";
        case SettingsScope::EditorState: return "editor_state";
    }
    return "?";
}

// ── SettingsRegistry ───────────────────────────────────────────────────────

uint32_t SettingsRegistry::RegisterAll() {
    const LocalSettingsList& local = GetLocalSettingsList();
    if (local.overflow)
        Log::Error("Settings: more than {} NOX_SETTINGS in one module; the rest are missing", LocalSettingsList::kCapacity);

    uint32_t registered = 0;
    for (uint32_t i = 0; i < local.count; ++i) {
        const LocalSettingsList::Entry& item = local.entries[i];
        if (Find(item.id)) continue; // already registered (RegisterAll called twice)

        ValidationError      error;
        const ComponentInfo* info = item.build(error);
        if (!info) {
            Log::Error("Settings '{}' not registered: {}", item.name, error.message);
            continue;
        }
        if (Find(info->name)) {
            Log::Error("Settings '{}' not registered: the name is used twice", item.name);
            continue;
        }
        if (info->alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            Log::Error("Settings '{}' not registered: alignment {} is not supported", item.name, info->alignment);
            continue;
        }

        auto storage = std::make_unique<unsigned char[]>(info->size);
        info->construct(storage.get());

        SettingsEntry entry;
        entry.info     = info;
        entry.scope    = item.scope;
        entry.category = item.category ? item.category : "";
        entry.value    = storage.get();
        m_entries.push_back(entry);
        m_storage.push_back(std::move(storage));
        ++registered;
    }
    return registered;
}

const SettingsEntry* SettingsRegistry::Find(const char* name) const {
    if (!name) return nullptr;
    for (const SettingsEntry& entry : m_entries)
        if (std::strcmp(entry.info->name, name) == 0) return &entry;
    return nullptr;
}

const SettingsEntry* SettingsRegistry::Find(const ComponentTypeID id) const {
    for (const SettingsEntry& entry : m_entries)
        if (entry.info->id == id) return &entry;
    return nullptr;
}

void SettingsRegistry::ResetToDefaults(const SettingsScope scope) {
    for (const SettingsEntry& entry : m_entries)
        if (entry.scope == scope) entry.info->construct(entry.value);
}

const std::string& SettingsRegistry::Preserved(const SettingsScope scope) const {
    return m_preserved[static_cast<uint32_t>(scope)];
}

void SettingsRegistry::SetPreserved(const SettingsScope scope, std::string json) {
    m_preserved[static_cast<uint32_t>(scope)] = std::move(json);
}

void SettingsRegistry::ReportMissing(const char* name) {
    if (m_reportedMissing) return;
    m_reportedMissing = true;
    Log::Error("Settings '{}' is used but not registered (SettingsRegistry::RegisterAll); defaults are used", name);
}

// ── SettingsFile ───────────────────────────────────────────────────────────

namespace {

constexpr size_t kMaxSettingsFileSize = 4u * 1024u * 1024u;

void Warn(SettingsLoadResult& result, const std::string& text) {
    Log::Warning("Settings: {}", text);
    if (result.warnings++ == 0) result.firstWarning = text;
}

} // namespace

namespace SettingsFile {

SettingsLoadResult LoadFromString(const char* text, const size_t length, SettingsRegistry& registry,
                                  const SettingsScope scope) {
    SettingsLoadResult result;
    result.found = text != nullptr;
    registry.ResetToDefaults(scope);
    registry.SetPreserved(scope, {});
    if (!text) return result;

    const Json root = Json::parse(text, text + length, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        Warn(result, std::string("the ") + ToString(scope) + " settings file is not valid JSON; defaults are used");
        return result;
    }
    if (const auto format = root.find("format");
        format == root.end() || !format->is_string() || format->get_ref<const std::string&>() != "noxsettings") {
        Warn(result, std::string("the ") + ToString(scope) + " settings file is not a noxsettings file; defaults are used");
        return result;
    }
    result.readable = true;

    if (const auto version = root.find("version"); version == root.end() || !version->is_number_unsigned()) {
        Warn(result, "missing or invalid version; read as version 1");
    } else if (version->get<uint64_t>() > kVersion) {
        Warn(result, "written by a newer editor (version " + std::to_string(version->get<uint64_t>()) +
                         "); what this version understands is read, the rest is kept");
    }
    if (const auto fileScope = root.find("scope");
        fileScope != root.end() && (!fileScope->is_string() || fileScope->get_ref<const std::string&>() != ToString(scope)))
        Warn(result, std::string("the file says it holds other settings than ") + ToString(scope) + "; read anyway");

    const auto settings = root.find("settings");
    if (settings == root.end()) return result; // nothing set: all defaults
    if (!settings->is_object()) {
        Warn(result, "\"settings\" is not an object; defaults are used");
        return result;
    }

    OrderedJson preserved = OrderedJson::object();
    for (const auto& section : settings->items()) {
        const std::string&   name  = section.key();
        const SettingsEntry* entry = registry.Find(name.c_str());

        if (!entry || entry->scope != scope) {
            // Not ours (removed from the code, or a newer editor's): kept as it is
            preserved[name] = OrderedJson::parse(section.value().dump());
            continue;
        }
        if (!section.value().is_object()) {
            Warn(result, name + " is not an object; defaults are used");
            continue;
        }

        const ComponentInfo& info = *entry->info;
        for (const auto& field : section.value().items()) {
            const FieldInfo* slot = FindField(info, field.key().c_str());
            if (!slot) {
                preserved[name][field.key()] = OrderedJson::parse(field.value().dump());
                continue;
            }
            if (const std::string error = ReflectedJson::ReadField(*slot, field.value(), entry->value); !error.empty())
                Warn(result, name + "." + field.key() + ": " + error + "; the default is used");
        }

        ValidationError error;
        if (!ValidateComponent(info, entry->value, error)) {
            Warn(result, name + ": " + error.message + "; all its defaults are used");
            info.construct(entry->value);
        }
    }

    if (!preserved.empty()) registry.SetPreserved(scope, preserved.dump());
    return result;
}

std::string SaveToString(const SettingsRegistry& registry, const SettingsScope scope) {
    // Sorted by name: registration order depends on static initialisation
    // order, which must not reorder a committed file
    std::vector<const SettingsEntry*> entries;
    for (uint32_t i = 0; i < registry.Count(); ++i)
        if (registry.At(i).scope == scope) entries.push_back(&registry.At(i));
    std::sort(entries.begin(), entries.end(), [](const SettingsEntry* a, const SettingsEntry* b) {
        return std::strcmp(a->info->name, b->info->name) < 0;
    });

    OrderedJson preserved = OrderedJson::object();
    if (const std::string& text = registry.Preserved(scope); !text.empty()) {
        preserved = OrderedJson::parse(text, nullptr, false);
        if (preserved.is_discarded() || !preserved.is_object()) preserved = OrderedJson::object();
    }

    OrderedJson settings = OrderedJson::object();
    for (const SettingsEntry* entry : entries) {
        OrderedJson fields = ReflectedJson::WriteFields(*entry->info, entry->value, true);
        // Unknown fields of this type: after the known ones; a known field always wins
        if (const auto kept = preserved.find(entry->info->name); kept != preserved.end() && kept->is_object()) {
            for (const auto& field : kept->items())
                if (!fields.contains(field.key())) fields[field.key()] = field.value();
            preserved.erase(kept);
        }
        settings[entry->info->name] = std::move(fields);
    }
    for (const auto& section : preserved.items()) // unknown types, after ours
        if (!settings.contains(section.key())) settings[section.key()] = section.value();

    OrderedJson root  = OrderedJson::object();
    root["format"]    = "noxsettings";
    root["version"]   = kVersion;
    root["scope"]     = ToString(scope);
    root["settings"]  = std::move(settings);
    return ReflectedJson::CollapseNumberArrays(root.dump(2, ' ', false, OrderedJson::error_handler_t::replace)) + "\n";
}

SettingsLoadResult Load(const char* path, SettingsRegistry& registry, const SettingsScope scope) {
    std::string text;
    if (!path || !ReadWholeFile(path, &text, kMaxSettingsFileSize)) {
        // Missing (first run) is normal: defaults, no warning
        return LoadFromString(nullptr, 0, registry, scope);
    }

    SettingsLoadResult result = LoadFromString(text.data(), text.size(), registry, scope);
    result.found = true;
    if (!result.readable) {
        // Keep the user's file before a save replaces it
        const std::string backup = std::string(path) + ".bak";
        if (WriteFileAtomic(backup.c_str(), text.data(), text.size()))
            Log::Warning("Settings: the unreadable file was copied to {}", backup);
    }
    return result;
}

bool Save(const char* path, const SettingsRegistry& registry, const SettingsScope scope) {
    if (!path) return false;
    std::error_code error;
    if (const std::filesystem::path parent = std::filesystem::path(path).parent_path(); !parent.empty())
        std::filesystem::create_directories(parent, error); // an error shows up as the write failing

    const std::string text = SaveToString(registry, scope);
    if (!WriteFileAtomic(path, text.data(), text.size())) {
        Log::Error("Settings: could not write {}", path);
        return false;
    }
    return true;
}

} // namespace SettingsFile