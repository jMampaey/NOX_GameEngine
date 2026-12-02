#include "asset_meta.hpp"
#include "model_meta.hpp"
#include "log.hpp"
#include "file_utils.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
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

    bool IsPowerOfTwo(const uint32_t v) { return v != 0 && (v & (v - 1)) == 0; }
}

// ── Type names ─────────────────────────────────────────────────────────────

bool EnvironmentImportSettings::IsValid(const char **badField) const {
    AssetMeta meta;
    ApplyTo(meta);
    return IsValidEnvironmentSettings(meta, badField);
}

const char* AssetTypeName(const AssetType type) {
    switch (type) {
        case AssetType::Mesh:          return "mesh";
        case AssetType::Texture:       return "texture";
        case AssetType::Material:      return "material";
        case AssetType::Model:         return "model";
        case AssetType::Skeleton:      return "skeleton";
        case AssetType::AnimationClip: return "animation";
        case AssetType::Environment:   return "environment";
    }
    return nullptr;
}

bool AssetTypeFromName(const char* name, AssetType* out) {
    if (!name || !out) return false;
    if (strcmp(name, "mesh") == 0)        { *out = AssetType::Mesh;          return true; }
    if (strcmp(name, "texture") == 0)     { *out = AssetType::Texture;       return true; }
    if (strcmp(name, "material") == 0)    { *out = AssetType::Material;      return true; }
    if (strcmp(name, "model") == 0)       { *out = AssetType::Model;         return true; }
    if (strcmp(name, "skeleton") == 0)    { *out = AssetType::Skeleton;      return true; }
    if (strcmp(name, "animation") == 0)   { *out = AssetType::AnimationClip; return true; }
    if (strcmp(name, "environment") == 0) { *out = AssetType::Environment;   return true; }
    return false;
}

const char* TextureUsageName(const TextureUsage usage) {
    switch (usage) {
        case TextureUsage::Color:  return "color";
        case TextureUsage::Data:   return "data";
        case TextureUsage::Normal: return "normal";
    }
    return nullptr;
}

bool TextureUsageFromName(const char* name, TextureUsage* out) {
    if (!name || !out) return false;
    if (strcmp(name, "color") == 0)  { *out = TextureUsage::Color;  return true; }
    if (strcmp(name, "data") == 0)   { *out = TextureUsage::Data;   return true; }
    if (strcmp(name, "normal") == 0) { *out = TextureUsage::Normal; return true; }
    return false;
}

bool IsValidEnvironmentSettings(const AssetMeta& meta, const char** badField) {
    const char* bad = nullptr;
    if (!IsPowerOfTwo(meta.envFaceSize) || meta.envFaceSize < ENV_META_MIN_FACE_SIZE ||
        meta.envFaceSize > ENV_META_MAX_FACE_SIZE)
        bad = "faceSize";
    else if (meta.envSampleCount < ENV_META_MIN_SAMPLE_COUNT || meta.envSampleCount > ENV_META_MAX_SAMPLE_COUNT)
        bad = "sampleCount";
    else if (!std::isfinite(meta.envClampRadiance) || meta.envClampRadiance < 0.f)
        bad = "clampRadiance";
    if (badField) *badField = bad;
    return bad == nullptr;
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
        return malformed("unknown \"type\" (expected \"mesh\", \"texture\", \"material\", \"model\" or \"environment\")");
    // Skeletons and clips only exist inside a model's .meta: a file of its own is never one
    if (meta.type == AssetType::Skeleton || meta.type == AssetType::AnimationClip)
        return malformed("\"skeleton\" and \"animation\" are sub-assets of a model, not files of their own");

    // ── Texture import settings (optional) ─────────────────────────────────
    // Missing: the default. Present with the wrong JSON type or an unknown
    // value: malformed, so a hand-edit like "srgb": "false" or
    // "usage": "colour" can't silently mean the default. Checked for every
    // type, applied to textures only.
    const bool   isTexture = meta.type == AssetType::Texture;
    TextureUsage usage     = TextureUsage::Color;
    bool         hasUsage  = false;

    if (const auto usageField = json.find("usage"); usageField != json.end()) {
        if (!usageField->is_string() ||
            !TextureUsageFromName(usageField->get_ref<const std::string&>().c_str(), &usage))
            return malformed("\"usage\" must be \"color\", \"data\" or \"normal\"");
        hasUsage = true;
    }

    // The setting "usage" replaced: still read, so older metas keep their
    // colour space. "usage" wins when a file has both
    if (const auto srgb = json.find("srgb"); srgb != json.end()) {
        if (!srgb->is_boolean()) return malformed("\"srgb\" must be true or false");
        if (!hasUsage) usage = srgb->get<bool>() ? TextureUsage::Color : TextureUsage::Data;
    }

    bool flipGreen = false;
    if (const auto flip = json.find("flipGreen"); flip != json.end()) {
        if (!flip->is_boolean()) return malformed("\"flipGreen\" must be true or false");
        flipGreen = flip->get<bool>();
    }

    if (isTexture) {
        meta.usage     = usage;
        meta.flipGreen = flipGreen;
    }

    // ── Environment import settings (optional) ─────────────────────────────
    // Same rules: checked for every type, applied to environments only
    AssetMeta env; // the defaults
    if (const auto field = json.find("faceSize"); field != json.end()) {
        if (!field->is_number_unsigned()) return malformed("\"faceSize\" must be a whole number");
        env.envFaceSize = static_cast<uint32_t>(std::min<uint64_t>(field->get<uint64_t>(), UINT32_MAX));
    }
    if (const auto field = json.find("sampleCount"); field != json.end()) {
        if (!field->is_number_unsigned()) return malformed("\"sampleCount\" must be a whole number");
        env.envSampleCount = static_cast<uint32_t>(std::min<uint64_t>(field->get<uint64_t>(), UINT32_MAX));
    }
    if (const auto field = json.find("clampRadiance"); field != json.end()) {
        if (!field->is_number()) return malformed("\"clampRadiance\" must be a number");
        env.envClampRadiance = static_cast<float>(field->get<double>());
    }
    if (const auto field = json.find("softenIrradiance"); field != json.end()) {
        if (!field->is_boolean()) return malformed("\"softenIrradiance\" must be true or false");
        env.envSoftenIrradiance = field->get<bool>();
    }
    if (const char* bad = nullptr; !IsValidEnvironmentSettings(env, &bad)) {
        const std::string reason = std::string("\"") + bad +
                                   "\" is out of range (faceSize: a power of two from 32 to 2048, "
                                   "sampleCount: 16 to 4096, clampRadiance: 0 or more)";
        return malformed(reason.c_str());
    }
    if (meta.type == AssetType::Environment) {
        meta.envFaceSize         = env.envFaceSize;
        meta.envSampleCount      = env.envSampleCount;
        meta.envClampRadiance    = env.envClampRadiance;
        meta.envSoftenIrradiance = env.envSoftenIrradiance;
    }

    // A model's "subAssets" list is read by ReadSubAssets (model_meta.hpp)

    *out = meta;
    return MetaReadResult::Ok;
}

// ── Write ──────────────────────────────────────────────────────────────────

bool WriteMeta(const char* metaPath, const AssetMeta& meta) {
    if (!metaPath || metaPath[0] == '\0' || !meta.id.IsValid()) return false;

    const char* typeName = AssetTypeName(meta.type);
    if (!typeName) return false;
    // Skeletons and clips live in their model's .meta, never in a file of their own
    if (meta.type == AssetType::Skeleton || meta.type == AssetType::AnimationClip) return false;

    // A model keeps the sub-assets its .meta already lists: only the
    // container's fields change here. WriteModelMeta replaces the list
    if (meta.type == AssetType::Model) return WriteModelMetaKeepingSubAssets(metaPath, meta);

    const char* usageName = TextureUsageName(meta.usage);
    if (meta.type == AssetType::Texture && !usageName) return false;
    if (meta.type == AssetType::Environment && !IsValidEnvironmentSettings(meta)) return false;

    char uuid[AssetID::kStringSize];
    meta.id.ToString(uuid, sizeof(uuid));

    // ordered_json keeps insertion order, so the file always reads
    // uuid, type, [import settings], metaVersion — same bytes every time.
    // Import settings are always written (visible, so they can be edited);
    // the legacy "srgb" never is
    nlohmann::ordered_json json;
    json["uuid"] = uuid;
    json["type"] = typeName;
    if (meta.type == AssetType::Texture) {
        json["usage"]     = usageName;
        json["flipGreen"] = meta.flipGreen;
    }
    if (meta.type == AssetType::Environment) {
        json["faceSize"]         = meta.envFaceSize;
        json["sampleCount"]      = meta.envSampleCount;
        json["clampRadiance"]    = meta.envClampRadiance;
        json["softenIrradiance"] = meta.envSoftenIrradiance;
    }
    json["metaVersion"] = ASSET_META_VERSION;
    const std::string text = json.dump(2) + "\n";

    // Temp file + replace, so a crash never leaves a half-written .meta
    if (!WriteFileAtomic(metaPath, text.data(), text.size())) {
        Log::Warning("[AssetMeta] '{}': write failed - the previous file is unchanged", metaPath);
        return false;
    }
    return true;
}