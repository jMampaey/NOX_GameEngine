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
        return type == AssetType::Mesh || type == AssetType::Texture || type == AssetType::Material;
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

    // The file as JSON. False with `error` when it exists but isn't a JSON
    // object; a missing file is a discarded value and true.
    bool ReadJson(const char* metaPath, nlohmann::json* out, std::string* error) {
        std::string text;
        if (!ReadWholeFile(metaPath, &text, kMaxMetaFileSize)) {
            if (!FileExists(metaPath)) {
                *out = nlohmann::json(nlohmann::json::value_t::discarded);
                return true;
            }
            if (error) *error = "could not be read";
            return false;
        }
        *out = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
        if (out->is_discarded() || !out->is_object()) {
            if (error) *error = "not a JSON object";
            return false;
        }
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

    // subAssets null: no "subAssets" field (a model that was never imported)
    bool WriteModelMetaFile(const char* metaPath, const AssetMeta& meta, const ModelImportSettings& settings,
                            const std::vector<SubAssetEntry>* subAssets) {
        if (!metaPath || metaPath[0] == '\0' || !meta.id.IsValid() || meta.type != AssetType::Model) return false;
        if (!IsValidScale(settings.scale)) return false;

        // ordered_json: the same key order (and so the same bytes) every time
        nlohmann::ordered_json json;
        json["uuid"]            = IdText(meta.id);
        json["type"]            = AssetTypeName(AssetType::Model);
        json["scale"]           = settings.scale;
        json["tangents"]        = TangentsName(settings.tangents);
        json["importMaterials"] = settings.importMaterials;

        if (subAssets) {
            nlohmann::ordered_json list = nlohmann::ordered_json::array();
            for (const SubAssetEntry& entry : *subAssets) {
                if (entry.key.empty() || !entry.id.IsValid() || !IsSubAssetType(entry.type)) return false;
                nlohmann::ordered_json item;
                item["key"]  = entry.key;
                item["uuid"] = IdText(entry.id);
                item["type"] = AssetTypeName(entry.type);
                list.push_back(std::move(item));
            }
            json["subAssets"] = std::move(list);
        }
        json["metaVersion"] = ASSET_META_VERSION;

        const std::string text = json.dump(2) + "\n";
        if (!WriteFileAtomic(metaPath, text.data(), text.size())) {
            Log::Warning("[AssetMeta] '{}': write failed - the previous file is unchanged", metaPath);
            return false;
        }
        return true;
    }
}

SubAssetReadResult ReadSubAssets(const char* metaPath, std::vector<SubAssetEntry>* out, std::string* error) {
    if (!metaPath || !out) return SubAssetReadResult::NotFound;

    nlohmann::json json;
    if (!ReadJson(metaPath, &json, error)) return SubAssetReadResult::Malformed;
    if (json.is_discarded()) return SubAssetReadResult::NotFound;

    const auto list = json.find("subAssets");
    if (list == json.end()) return SubAssetReadResult::Absent;
    if (!list->is_array()) return Fail(error, "\"subAssets\" must be an array");

    std::vector<SubAssetEntry> entries;
    entries.reserve(list->size());
    for (const nlohmann::json& item : *list) {
        if (!item.is_object()) return Fail(error, "a \"subAssets\" entry is not an object");

        const auto key  = item.find("key");
        const auto uuid = item.find("uuid");
        const auto type = item.find("type");
        if (key == item.end() || !key->is_string() || key->get_ref<const std::string&>().empty())
            return Fail(error, "a \"subAssets\" entry has a missing or empty \"key\"");
        if (uuid == item.end() || !uuid->is_string())
            return Fail(error, "a \"subAssets\" entry has a missing \"uuid\"");
        if (type == item.end() || !type->is_string())
            return Fail(error, "a \"subAssets\" entry has a missing \"type\"");

        SubAssetEntry entry;
        entry.key = key->get<std::string>();
        if (!AssetID::FromString(uuid->get_ref<const std::string&>().c_str(), &entry.id) || !entry.id.IsValid())
            return Fail(error, "a \"subAssets\" entry has an invalid \"uuid\"");
        if (!AssetTypeFromName(type->get_ref<const std::string&>().c_str(), &entry.type) ||
            !IsSubAssetType(entry.type))
            return Fail(error, "a \"subAssets\" entry has an unknown \"type\"");

        for (const SubAssetEntry& other : entries) {
            if (other.key == entry.key) return Fail(error, "two \"subAssets\" entries have the same \"key\"");
            if (other.id == entry.id) return Fail(error, "two \"subAssets\" entries have the same \"uuid\"");
        }
        entries.push_back(std::move(entry));
    }

    *out = std::move(entries);
    return SubAssetReadResult::Ok;
}

bool ReadModelImportSettings(const char* metaPath, ModelImportSettings* out, std::string* error) {
    if (!metaPath || !out) return false;
    nlohmann::json json;
    if (!ReadJson(metaPath, &json, error)) return false;
    if (json.is_discarded()) {
        *out = ModelImportSettings{};
        return true;
    }
    return SettingsFromJson(json, out, error);
}

bool WriteModelMeta(const char* metaPath, const AssetMeta& meta, const std::vector<SubAssetEntry>& subAssets) {
    ModelImportSettings settings;
    if (!ReadModelImportSettings(metaPath, &settings)) return false; // never lose a hand-edit
    return WriteModelMetaFile(metaPath, meta, settings, &subAssets);
}

bool WriteModelMetaWithSettings(const char* metaPath, const AssetMeta& meta, const ModelImportSettings& settings) {
    std::vector<SubAssetEntry> subAssets;
    switch (ReadSubAssets(metaPath, &subAssets)) {
        case SubAssetReadResult::Ok:        return WriteModelMetaFile(metaPath, meta, settings, &subAssets);
        case SubAssetReadResult::Absent:
        case SubAssetReadResult::NotFound:  return WriteModelMetaFile(metaPath, meta, settings, nullptr);
        case SubAssetReadResult::Malformed: return false;
    }
    return false;
}

bool WriteModelMetaKeepingSubAssets(const char* metaPath, const AssetMeta& meta) {
    ModelImportSettings settings;
    if (!ReadModelImportSettings(metaPath, &settings)) return false;

    std::vector<SubAssetEntry> subAssets;
    if (ReadSubAssets(metaPath, &subAssets) == SubAssetReadResult::Ok)
        return WriteModelMetaFile(metaPath, meta, settings, &subAssets);
    // No list yet (or an unreadable one, which this mustn't paper over with
    // an empty list): write the container alone, so the next scan imports it
    return WriteModelMetaFile(metaPath, meta, settings, nullptr);
}

std::vector<SubAssetEntry> SyncSubAssets(const std::vector<SubAssetEntry>& existing,
                                         const std::vector<std::string>& keys, const AssetType type) {
    std::vector<SubAssetEntry> result;
    result.reserve(keys.size());
    for (const std::string& key : keys) {
        const auto known = std::find_if(existing.begin(), existing.end(), [&](const SubAssetEntry& entry) {
            return entry.key == key && entry.type == type;
        });
        result.push_back({key, known != existing.end() ? known->id : AssetID::Generate(), type});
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