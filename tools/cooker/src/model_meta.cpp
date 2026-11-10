#include "model_meta.hpp"
#include "file_utils.hpp"
#include "log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
    constexpr size_t kMaxMetaFileSize = 64 * 1024; // as in asset_meta.cpp

    SubAssetReadResult Fail(std::string* error, const char* reason) {
        if (error) *error = reason;
        return SubAssetReadResult::Malformed;
    }

    bool IsSubAssetType(const AssetType type) {
        // A model inside a model makes no sense; the rest may be sub-assets
        return type == AssetType::Mesh || type == AssetType::Texture || type == AssetType::Material ||
               type == AssetType::Skeleton || type == AssetType::AnimationClip;
    }

    std::string IdText(const AssetID id) {
        char text[AssetID::kStringSize];
        id.ToString(text, sizeof(text));
        return text;
    }

    const char* TangentsName(const ModelTangents tangents) {
        return tangents == ModelTangents::Generate ? "generate" : "auto";
    }

    bool IsValidScale(const float scale) { return std::isfinite(scale) && scale > 0.f; }

    bool FileExists(const char* path) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
        fclose(f);
        return true;
    }

    bool SettingsFromJson(const nlohmann::json& json, ModelImportSettings* out, std::string* error) {
        auto fail = [error](const char* reason) {
            if (error) *error = reason;
            return false;
        };

        ModelImportSettings settings;
        if (const auto scale = json.find("scale"); scale != json.end()) {
            if (!scale->is_number()) return fail("\"scale\" must be a number");
            settings.scale = static_cast<float>(scale->get<double>());
            if (!IsValidScale(settings.scale)) return fail("\"scale\" must be greater than 0");
        }
        if (const auto tangents = json.find("tangents"); tangents != json.end()) {
            const std::string* name = tangents->is_string() ? &tangents->get_ref<const std::string&>() : nullptr;
            if (name && *name == "auto") settings.tangents = ModelTangents::Auto;
            else if (name && *name == "generate") settings.tangents = ModelTangents::Generate;
            else return fail("\"tangents\" must be \"auto\" or \"generate\"");
        }
        if (const auto materials = json.find("importMaterials"); materials != json.end()) {
            if (!materials->is_boolean()) return fail("\"importMaterials\" must be true or false");
            settings.importMaterials = materials->get<bool>();
        }
        *out = settings;
        return true;
    }

    // One list entry's "key" and "uuid"
    bool KeyAndId(const nlohmann::json& item, const char* list, std::string* key, AssetID* id, std::string* error) {
        auto fail = [&](const char* what) {
            if (error) *error = std::string("a \"") + list + "\" entry " + what;
            return false;
        };
        if (!item.is_object()) return fail("is not an object");
        const auto k = item.find("key");
        const auto u = item.find("uuid");
        if (k == item.end() || !k->is_string() || k->get_ref<const std::string&>().empty())
            return fail("has a missing or empty \"key\"");
        if (u == item.end() || !u->is_string() || !AssetID::FromString(u->get_ref<const std::string&>().c_str(), id) ||
            !id->IsValid())
            return fail("has a missing or invalid \"uuid\"");
        *key = k->get<std::string>();
        return true;
    }

    template <typename Entry>
    bool HasDuplicates(const std::vector<Entry>& entries) {
        for (size_t i = 0; i < entries.size(); ++i)
            for (size_t j = i + 1; j < entries.size(); ++j)
                if (entries[i].key == entries[j].key || entries[i].id == entries[j].id) return true;
        return false;
    }
}

SubAssetReadResult ReadModelMeta(const char* metaPath, ModelMetaData* out, std::string* error) {
    if (!metaPath || !out) return SubAssetReadResult::NotFound;

    std::string text;
    if (!ReadWholeFile(metaPath, &text, kMaxMetaFileSize)) {
        if (!FileExists(metaPath)) return SubAssetReadResult::NotFound;
        return Fail(error, "could not be read");
    }
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (json.is_discarded() || !json.is_object()) return Fail(error, "not a JSON object");

    ModelMetaData data;
    if (const auto uuid = json.find("uuid"); uuid != json.end() && uuid->is_string())
        AssetID::FromString(uuid->get_ref<const std::string&>().c_str(), &data.container.id);
    data.container.type = AssetType::Model;

    if (!SettingsFromJson(json, &data.settings, error)) return SubAssetReadResult::Malformed;

    // ── subAssets ──────────────────────────────────────────────────────────
    if (const auto list = json.find("subAssets"); list != json.end()) {
        if (!list->is_array()) return Fail(error, "\"subAssets\" must be an array");
        data.hasSubAssets = true;
        for (const nlohmann::json& item : *list) {
            SubAssetEntry entry;
            if (!KeyAndId(item, "subAssets", &entry.key, &entry.id, error)) return SubAssetReadResult::Malformed;
            const auto type = item.find("type");
            if (type == item.end() || !type->is_string() ||
                !AssetTypeFromName(type->get_ref<const std::string&>().c_str(), &entry.type) ||
                !IsSubAssetType(entry.type))
                return Fail(error, "a \"subAssets\" entry has a missing or unknown \"type\"");
            if (const auto usage = item.find("usage"); usage != item.end()) {
                if (entry.type != AssetType::Texture || !usage->is_string() ||
                    !TextureUsageFromName(usage->get_ref<const std::string&>().c_str(), &entry.usage))
                    return Fail(error, "a \"subAssets\" entry has an unknown \"usage\" (textures only)");
            }
            if (const auto flip = item.find("flipGreen"); flip != item.end()) {
                if (entry.type != AssetType::Texture || !flip->is_boolean())
                    return Fail(error, "a \"subAssets\" entry has a bad \"flipGreen\" (textures only, true or false)");
                entry.flipGreen = flip->get<bool>();
            }
            if (const auto label = item.find("label"); label != item.end()) {
                if (!label->is_string()) return Fail(error, "a \"subAssets\" entry has a \"label\" that isn't text");
                entry.label = label->get<std::string>();
            }
            data.subAssets.push_back(std::move(entry));
        }
        if (HasDuplicates(data.subAssets)) return Fail(error, "two \"subAssets\" entries share a \"key\" or \"uuid\"");
    }

    if (const auto version = json.find("importVersion"); version != json.end()) {
        if (!version->is_number_unsigned()) return Fail(error, "\"importVersion\" must be a whole number");
        data.importVersion = version->get<uint32_t>();
    }

    // ── materialRemap ──────────────────────────────────────────────────────
    // (The step-5 "materials" list is ignored: the files it named are the
    // user's to delete, and the next write drops it.)
    if (const auto list = json.find("materialRemap"); list != json.end()) {
        if (!list->is_array()) return Fail(error, "\"materialRemap\" must be an array");
        for (const nlohmann::json& item : *list) {
            MaterialRef ref;
            if (!KeyAndId(item, "materialRemap", &ref.key, &ref.id, error)) return SubAssetReadResult::Malformed;
            data.materialRemap.push_back(std::move(ref));
        }
        // Two keys may share one .noxmat (one extracted material for both), so
        // only keys must be unique
        for (size_t i = 0; i < data.materialRemap.size(); ++i)
            for (size_t j = i + 1; j < data.materialRemap.size(); ++j)
                if (data.materialRemap[i].key == data.materialRemap[j].key)
                    return Fail(error, "two \"materialRemap\" entries share a \"key\"");
    }

    *out = std::move(data);
    return out->hasSubAssets ? SubAssetReadResult::Ok : SubAssetReadResult::Absent;
}

bool WriteModelMeta(const char* metaPath, const ModelMetaData& data) {
    if (!metaPath || metaPath[0] == '\0' || !data.container.id.IsValid() || data.container.type != AssetType::Model)
        return false;
    if (!IsValidScale(data.settings.scale)) return false;

    // ordered_json: the same key order (and so the same bytes) every time
    nlohmann::ordered_json json;
    json["uuid"]            = IdText(data.container.id);
    json["type"]            = AssetTypeName(AssetType::Model);
    json["scale"]           = data.settings.scale;
    json["tangents"]        = TangentsName(data.settings.tangents);
    json["importMaterials"] = data.settings.importMaterials;

    if (data.hasSubAssets) {
        nlohmann::ordered_json list = nlohmann::ordered_json::array();
        for (const SubAssetEntry& entry : data.subAssets) {
            if (entry.key.empty() || !entry.id.IsValid() || !IsSubAssetType(entry.type)) return false;
            nlohmann::ordered_json item;
            item["key"]  = entry.key;
            item["uuid"] = IdText(entry.id);
            item["type"] = AssetTypeName(entry.type);
            if (entry.type == AssetType::Texture) {
                item["usage"]     = TextureUsageName(entry.usage);
                item["flipGreen"] = entry.flipGreen;
            }
            if (!entry.label.empty()) item["label"] = entry.label;
            list.push_back(std::move(item));
        }
        json["subAssets"]     = std::move(list);
        json["importVersion"] = data.importVersion;
    }
    if (!data.materialRemap.empty()) {
        nlohmann::ordered_json list = nlohmann::ordered_json::array();
        for (const MaterialRef& ref : data.materialRemap) {
            if (ref.key.empty() || !ref.id.IsValid()) return false;
            nlohmann::ordered_json item;
            item["key"]  = ref.key;
            item["uuid"] = IdText(ref.id);
            list.push_back(std::move(item));
        }
        json["materialRemap"] = std::move(list);
    }
    json["metaVersion"] = ASSET_META_VERSION;

    const std::string text = json.dump(2) + "\n";
    if (!WriteFileAtomic(metaPath, text.data(), text.size())) {
        Log::Warning("[AssetMeta] '{}': write failed - the previous file is unchanged", metaPath);
        return false;
    }
    return true;
}

SubAssetReadResult ReadSubAssets(const char* metaPath, std::vector<SubAssetEntry>* out, std::string* error) {
    if (!out) return SubAssetReadResult::NotFound;
    ModelMetaData            data;
    const SubAssetReadResult result = ReadModelMeta(metaPath, &data, error);
    if (result == SubAssetReadResult::Ok) *out = std::move(data.subAssets);
    return result;
}

bool ReadModelImportSettings(const char* metaPath, ModelImportSettings* out, std::string* error) {
    if (!metaPath || !out) return false;
    ModelMetaData data;
    switch (ReadModelMeta(metaPath, &data, error)) {
        case SubAssetReadResult::Ok:
        case SubAssetReadResult::Absent:   *out = data.settings; return true;
        case SubAssetReadResult::NotFound: *out = ModelImportSettings{}; return true;
        case SubAssetReadResult::Malformed: return false;
    }
    return false;
}

namespace {
    // Read the file (an absent one is empty), let `change` edit it, write it
    // back with `meta` as the container. Never writes over a broken file
    template <typename Change>
    bool Update(const char* metaPath, const AssetMeta& meta, Change&& change) {
        ModelMetaData data;
        if (ReadModelMeta(metaPath, &data) == SubAssetReadResult::Malformed) return false;
        data.container = meta;
        change(data);
        return WriteModelMeta(metaPath, data);
    }
}

bool WriteModelMeta(const char* metaPath, const AssetMeta& meta, const std::vector<SubAssetEntry>& subAssets) {
    return Update(metaPath, meta, [&](ModelMetaData& data) {
        data.hasSubAssets = true;
        data.subAssets    = subAssets;
    });
}

bool WriteModelMetaWithSettings(const char* metaPath, const AssetMeta& meta, const ModelImportSettings& settings) {
    if (!IsValidScale(settings.scale)) return false;
    return Update(metaPath, meta, [&](ModelMetaData& data) { data.settings = settings; });
}

bool WriteModelMetaWithTextureSettings(const char* metaPath, const AssetMeta& meta, const std::string& key,
                                       const TextureUsage usage, const bool flipGreen) {
    ModelMetaData current;
    if (ReadModelMeta(metaPath, &current) != SubAssetReadResult::Ok) return false;
    const SubAssetEntry* known = current.Find(key);
    if (!known || known->type != AssetType::Texture) return false; // never write for nothing
    return Update(metaPath, meta, [&](ModelMetaData& data) {
        for (SubAssetEntry& entry : data.subAssets)
            if (entry.key == key) {
                entry.usage     = usage;
                entry.flipGreen = flipGreen;
            }
    });
}

bool WriteModelMetaWithRemap(const char* metaPath, const AssetMeta& meta, const std::vector<MaterialRef>& remap) {
    return Update(metaPath, meta, [&](ModelMetaData& data) { data.materialRemap = remap; });
}

bool WriteModelMetaKeepingSubAssets(const char* metaPath, const AssetMeta& meta) {
    return Update(metaPath, meta, [](ModelMetaData&) {});
}

std::vector<SubAssetEntry> SyncSubAssets(const std::vector<SubAssetEntry>& existing,
                                         const std::vector<std::string>& keys, const AssetType type) {
    std::vector<SubAssetEntry> result;
    result.reserve(keys.size());
    for (const std::string& key : keys) {
        const auto known = std::find_if(existing.begin(), existing.end(), [&](const SubAssetEntry& entry) {
            return entry.key == key && entry.type == type;
        });
        if (known != existing.end()) {
            result.push_back(*known);
            continue;
        }
        SubAssetEntry entry;
        entry.key  = key;
        entry.id   = AssetID::Generate();
        entry.type = type;
        result.push_back(std::move(entry));
    }
    return result;
}

std::string MakeSubAssetPath(const std::string& sourcePath, const std::string& key) {
    return sourcePath + kSubAssetSeparator + key;
}

bool SplitSubAssetPath(const std::string& path, std::string* source, std::string* key) {
    const size_t at = path.find(kSubAssetSeparator);
    if (at == std::string::npos) return false;
    if (source) *source = path.substr(0, at);
    if (key) *key = path.substr(at + 1);
    return true;
}

std::string SourceFileOf(const std::string& path) {
    std::string source;
    return SplitSubAssetPath(path, &source, nullptr) ? source : path;
}