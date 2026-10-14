#include "asset_meta.hpp"
#include "log.hpp"
#include "file_utils.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstring>
#include <string>


namespace {
    // A .meta is a few dozen bytes; anything much larger is not one of ours
    constexpr size_t kMaxMetaFileSize = 64 * 1024;

    bool FileExists(const char* path) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
        fclose(f);
        return true;
    }
}

// ── Type names ─────────────────────────────────────────────────────────────

const char* AssetTypeName(const AssetType type) {
    switch (type) {
        case AssetType::Mesh:    return "mesh";
        case AssetType::Texture:  return "texture";
        case AssetType::Material: return "material";
    }
    return nullptr;
}

bool AssetTypeFromName(const char* name, AssetType* out) {
    if (!name || !out) return false;
    if (strcmp(name, "mesh") == 0)    { *out = AssetType::Mesh;    return true; }
    if (strcmp(name, "texture") == 0)  { *out = AssetType::Texture;  return true; }
    if (strcmp(name, "material") == 0) { *out = AssetType::Material; return true; }
    return false;
}

// ── Paths ──────────────────────────────────────────────────────────────────

bool MakeMetaPath(char* out, const uint32_t size, const char* sourcePath) {
    if (!out || size == 0) return false;
    out[0] = '\0';
    if (!sourcePath || sourcePath[0] == '\0') return false;

    const int written = snprintf(out, size, "%s.meta", sourcePath);
    if (written < 0 || static_cast<uint32_t>(written) >= size) {
        out[0] = '\0'; // never hand back a truncated path
        return false;
    }
    return true;
}

// ── Read ───────────────────────────────────────────────────────────────────

MetaReadResult ReadMeta(const char* metaPath, AssetMeta* out) {
    if (!metaPath || !out) return MetaReadResult::NotFound;

    std::string text;
    if (!ReadWholeFile(metaPath, &text, kMaxMetaFileSize)) {
        if (!FileExists(metaPath)) return MetaReadResult::NotFound;
        Log::Warning("[AssetMeta] '{}': could not be read (or is larger than {} bytes)", metaPath, kMaxMetaFileSize);
        return MetaReadResult::Malformed;
    }

    // allow_exceptions = false: a parse error returns a "discarded" value
    // instead of throwing, and every access below is type-checked first
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);

    auto malformed = [metaPath](const char* reason) {
        Log::Warning("[AssetMeta] '{}': {}", metaPath, reason);
        return MetaReadResult::Malformed;
    };

    if (json.is_discarded()) return malformed("not valid JSON");
    if (!json.is_object())   return malformed("not a JSON object");

    // metaVersion first: a newer file may have changed the other fields
    const auto version = json.find("metaVersion");
    if (version == json.end() || !version->is_number_integer())
        return malformed("missing or non-integer \"metaVersion\"");

    const int64_t versionValue = version->get<int64_t>();
    if (versionValue > static_cast<int64_t>(ASSET_META_VERSION)) {
        Log::Warning("[AssetMeta] '{}': metaVersion {} is newer than this engine supports ({}) - leaving it untouched",
                     metaPath, versionValue, ASSET_META_VERSION);
        return MetaReadResult::UnsupportedVersion;
    }
    if (versionValue < 1) return malformed("\"metaVersion\" must be at least 1");

    const auto uuid = json.find("uuid");
    if (uuid == json.end() || !uuid->is_string()) return malformed("missing or non-string \"uuid\"");

    AssetMeta meta;
    if (!AssetID::FromString(uuid->get_ref<const std::string&>().c_str(), &meta.id))
        return malformed("\"uuid\" is not a valid UUID");
    if (!meta.id.IsValid()) return malformed("\"uuid\" is the all-zero UUID");

    const auto type = json.find("type");
    if (type == json.end() || !type->is_string()) return malformed("missing or non-string \"type\"");
    if (!AssetTypeFromName(type->get_ref<const std::string&>().c_str(), &meta.type))
        return malformed("unknown \"type\" (expected \"mesh\", \"texture\" or \"material\")");

    // ── Import settings (optional) ─────────────────────────────────────────
    // Missing: the default. Present with the wrong JSON type: malformed, so a
    // hand-edit like "srgb": "false" can't silently mean true.
    if (const auto srgb = json.find("srgb"); srgb != json.end()) {
        if (!srgb->is_boolean()) return malformed("\"srgb\" must be true or false");
        if (meta.type == AssetType::Texture) meta.srgb = srgb->get<bool>();
    }

    *out = meta;
    return MetaReadResult::Ok;
}

// ── Write ──────────────────────────────────────────────────────────────────

bool WriteMeta(const char* metaPath, const AssetMeta& meta) {
    if (!metaPath || metaPath[0] == '\0' || !meta.id.IsValid()) return false;

    const char* typeName = AssetTypeName(meta.type);
    if (!typeName) return false;

    char uuid[AssetID::kStringSize];
    meta.id.ToString(uuid, sizeof(uuid));

    // ordered_json keeps insertion order, so the file always reads
    // uuid, type, [import settings], metaVersion — same bytes every time
    nlohmann::ordered_json json;
    json["uuid"] = uuid;
    json["type"] = typeName;
    if (meta.type == AssetType::Texture) json["srgb"] = meta.srgb; // always written: visible, so it can be edited
    json["metaVersion"] = ASSET_META_VERSION;
    const std::string text = json.dump(2) + "\n";

    // Temp file + replace, so a crash never leaves a half-written .meta
    if (!WriteFileAtomic(metaPath, text.data(), text.size())) {
        Log::Warning("[AssetMeta] '{}': write failed - the previous file is unchanged", metaPath);
        return false;
    }
    return true;
}