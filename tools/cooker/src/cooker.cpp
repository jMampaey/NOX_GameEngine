#include "cooker.hpp"
#include "model_cook.hpp"
#include "obj_parser.hpp"
#include "texture_mips.hpp"
#include "mesh_tangents.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"
#include "nox_mat.hpp"
#include "file_utils.hpp"
#include "log.hpp"
#include "environment_cook.hpp"

#include <stb_image.h>
#include <nlohmann/json.hpp>

#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

// ── CookMesh ───────────────────────────────────────────────────────────────

bool CookMesh(const char* src, const AssetID id, const char* dst) {
    if (!src || !dst) return false;

    ObjParser parser;
    if (!parser.Parse(src)) {
        Log::Error("[cooker] failed to parse '{}'", src);
        return false;
    }

    // Tangents (MikkTSpace); splits vertices where a seam needs two tangents
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    if (!MeshTangents::Generate(parser.vertices, parser.vertexCount, parser.indices, parser.indexCount, vertices,
                                indices)) {
        Log::Error("[cooker] '{}': tangent generation failed", src);
        return false;
    }
    const auto vertexCount = static_cast<uint32_t>(vertices.size());
    const auto indexCount  = static_cast<uint32_t>(indices.size());

    // An OBJ is one submesh covering everything, with no default material:
    // it draws with the entity's nox.Material, as it always has
    if (!WriteNoxMesh(dst, id, vertices, indices, {{0, indexCount, INVALID_ASSET}})) {
        Log::Error("[cooker] failed to write '{}'", dst);
        return false;
    }

    // The re-weld can also merge OBJ corners that were equal in value, so the
    // count may go down as well as up
    Log::Info("[cooker] {} -> {} ({} verts, {} indices; {} verts before tangents)", src, dst, vertexCount,
              indexCount, parser.vertexCount);
    return true;
}

// ── CookTexture ────────────────────────────────────────────────────────────

bool CookTexture(const char* src, const AssetID id, const char* dst) {
    if (!src || !dst) return false;

    // Import settings from "<src>.meta". No meta (a test or a bare CLI cook)
    // or one that can't be read: the defaults. ReadMeta logs a broken one;
    // ResolveSourceMeta has already refused those for the UUID-based cooks
    AssetMeta meta;
    char      metaPath[1024];
    if (MakeMetaPath(metaPath, sizeof(metaPath), src) && ReadMeta(metaPath, &meta) == MetaReadResult::Ok &&
        meta.type == AssetType::Texture)
        return CookTexture(src, id, dst, meta.usage, meta.flipGreen);
    const AssetMeta defaults;
    return CookTexture(src, id, dst, defaults.usage, defaults.flipGreen);
}

bool CookTexture(const char* src, const AssetID id, const char* dst, const bool srgb) {
    return CookTexture(src, id, dst, srgb ? TextureUsage::Color : TextureUsage::Data, false);
}

namespace {
    // The shared tail of both texture cooks: RGBA8 pixels (freed here) to a .noxtex
    bool CookTexturePixels(const char* label, uint8_t* pixels, const int width, const int height, const AssetID id,
                           const char* dst, const TextureUsage usage, const bool flipGreen) {
        const char* src = label; // the source's name in the log
        // Every level, largest first: the .noxtex v4 pixel layout
        uint32_t mipCount = 0;
        const std::vector<uint8_t> chain = TextureMips::BuildChain(pixels, static_cast<uint32_t>(width),
                                                                   static_cast<uint32_t>(height), usage, flipGreen,
                                                                   &mipCount);
        stbi_image_free(pixels);
        if (chain.empty()) {
            Log::Error("[cooker] '{}': empty image", src);
            return false;
        }

        NoxTexHeader header{};
        header.magic    = NOX_TEX_MAGIC;
        header.version  = NOX_TEX_VERSION;
        header.width    = static_cast<uint32_t>(width);
        header.height   = static_cast<uint32_t>(height);
        header.id       = id;
        header.flags    = (usage == TextureUsage::Color ? NOX_TEX_FLAG_SRGB : 0u) |
                          (usage == TextureUsage::Normal ? NOX_TEX_FLAG_NORMAL : 0u);
        header.mipCount = mipCount;

        FILE* f = nullptr;
        if (fopen_s(&f, dst, "wb") != 0 || !f) {
            Log::Error("[cooker] cannot write '{}'", dst);
            return false;
        }

        bool ok = true;
        ok = ok && (fwrite(&header,      sizeof(header), 1,            f) == 1);
        ok = ok && (fwrite(chain.data(), 1,              chain.size(), f) == chain.size());
        ok = (fclose(f) == 0) && ok;

        if (!ok) {
            Log::Error("[cooker] failed to write '{}'", dst);
            return false;
        }

        Log::Info("[cooker] {} -> {} ({}x{} RGBA8, {} mips, {}{})", src, dst, width, height, mipCount,
                  TextureUsageName(usage), flipGreen ? ", green flipped" : "");
        return true;
    }
}

bool CookTexture(const char* src, const AssetID id, const char* dst, const TextureUsage usage,
                 const bool flipGreen) {
    if (!src || !dst) return false;

    int width = 0, height = 0, channels = 0;
    uint8_t* pixels = stbi_load(src, &width, &height, &channels, 4);
    if (!pixels) {
        Log::Error("[cooker] stbi_load failed for '{}': {}", src, stbi_failure_reason());
        return false;
    }
    return CookTexturePixels(src, pixels, width, height, id, dst, usage, flipGreen);
}

bool CookTextureFromMemory(const uint8_t* bytes, const size_t size, const char* label, const AssetID id,
                           const char* dst, const TextureUsage usage, const bool flipGreen) {
    if (!bytes || size == 0 || !dst) return false;
    if (!label) label = "<memory>";
    if (size > static_cast<size_t>(INT32_MAX)) {
        Log::Error("[cooker] '{}': image too large", label);
        return false;
    }

    int width = 0, height = 0, channels = 0;
    uint8_t* pixels = stbi_load_from_memory(bytes, static_cast<int>(size), &width, &height, &channels, 4);
    if (!pixels) {
        Log::Error("[cooker] stbi_load failed for '{}': {}", label, stbi_failure_reason());
        return false;
    }
    return CookTexturePixels(label, pixels, width, height, id, dst, usage, flipGreen);
}

// ── Material source (.noxmat) ──────────────────────────────────────────────

namespace {
    bool ParseHexColor(const std::string& text, uint32_t* out) {
        if (text.size() != 8) return false;
        uint32_t value = 0;
        for (const char c : text) {
            uint32_t digit;
            if (c >= '0' && c <= '9')      digit = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
            else return false;
            value = (value << 4) | digit;
        }
        *out = value;
        return true;
    }

    bool Fail(std::string* error, std::string message) {
        if (error) *error = std::move(message);
        return false;
    }

    // The keys each source version may contain
    constexpr const char* kKeysV1[] = {"format", "version", "texture", "tint"};
    constexpr const char* kKeysV2[] = {"format",           "version",           "baseColor",
                                       "baseColorTexture", "metallic",          "roughness",
                                       "metallicRoughnessTexture",              "normalTexture",
                                       "normalStrength",   "occlusionTexture",  "occlusionStrength",
                                       "emissive",         "emissiveIntensity", "emissiveTexture",
                                       "alphaMode",        "alphaCutoff"};

    template<size_t N>
    bool IsKnownKey(const std::string& key, const char* const (&keys)[N]) {
        for (const char* known : keys)
            if (key == known) return true;
        return false;
    }

    // An optional texture key: UUID or null. Missing leaves *out alone
    bool ReadTexture(const nlohmann::json& json, const char* key, AssetID* out, std::string* error) {
        const auto it = json.find(key);
        if (it == json.end() || it->is_null()) return true;
        AssetID id;
        if (!it->is_string() || !AssetID::FromString(it->get_ref<const std::string&>().c_str(), &id))
            return Fail(error, std::string("\"") + key + "\" must be a UUID or null");
        if (!id.IsValid()) return Fail(error, std::string("\"") + key + "\": use null for no texture, not the zero UUID");
        *out = id;
        return true;
    }

    // An optional colour key: 8 hex digits. Missing leaves *out alone
    bool ReadColor(const nlohmann::json& json, const char* key, uint32_t* out, std::string* error) {
        const auto it = json.find(key);
        if (it == json.end()) return true;
        if (!it->is_string() || !ParseHexColor(it->get_ref<const std::string&>(), out))
            return Fail(error, std::string("\"") + key + "\" must be 8 hex digits (RRGGBBAA as packed)");
        return true;
    }

    // An optional number key. Missing leaves *out alone; the range is checked
    // afterwards for the whole material (IsValidMaterial)
    bool ReadNumber(const nlohmann::json& json, const char* key, float* out, std::string* error) {
        const auto it = json.find(key);
        if (it == json.end()) return true;
        if (!it->is_number()) return Fail(error, std::string("\"") + key + "\" must be a number");
        *out = static_cast<float>(it->get<double>());
        return true;
    }

    const char* AlphaModeName(const MaterialAlphaMode mode) {
        switch (mode) {
            case MaterialAlphaMode::Opaque: return "opaque";
            case MaterialAlphaMode::Mask:   return "mask";
        }
        return "opaque";
    }

    // Shortest text that reads back as the same float ("0.5", "1", "0.1"), so
    // a load and a save of an unchanged material change no byte
    std::string FloatText(const float value) {
        char       buffer[32];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        return std::string(buffer, result.ptr);
    }

    std::string TextureText(const AssetID& id) {
        if (!id.IsValid()) return "null";
        char text[AssetID::kStringSize];
        id.ToString(text, sizeof(text));
        return std::string("\"") + text + "\"";
    }

    std::string ColorText(const uint32_t color) {
        char text[11];
        snprintf(text, sizeof(text), "\"%08X\"", color);
        return text;
    }
}

bool ParseMaterialSource(const std::string& text, MaterialSource* out, std::string* error) {
    if (!out) return Fail(error, "no output");

    // No exceptions out of here: the cooker runs on the watcher thread
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (json.is_discarded()) return Fail(error, "not valid JSON");
    if (!json.is_object()) return Fail(error, "expected a JSON object");

    const auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get_ref<const std::string&>() != "noxmat")
        return Fail(error, "\"format\" must be \"noxmat\"");

    const auto version = json.find("version");
    if (version == json.end() || !version->is_number_unsigned())
        return Fail(error, "\"version\" must be a positive integer");
    const uint64_t v = version->get<uint64_t>();
    if (v > NOXMAT_SOURCE_VERSION)
        return Fail(error, "version " + std::to_string(v) + " is newer than this editor reads (" +
                               std::to_string(NOXMAT_SOURCE_VERSION) + ")");
    if (v == 0) return Fail(error, "\"version\" must be a positive integer");

    // Each version has its own keys: a v1 key in a v2 file (or the other way
    // round) is as wrong as a typo
    for (auto it = json.begin(); it != json.end(); ++it) {
        const bool known = v == 1 ? IsKnownKey(it.key(), kKeysV1) : IsKnownKey(it.key(), kKeysV2);
        if (!known) return Fail(error, "unknown key '" + it.key() + "' in a version " + std::to_string(v) + " file");
    }

    MaterialSource material;
    if (v == 1) {
        // texture -> base colour texture, tint -> base colour; the rest default
        if (!ReadTexture(json, "texture", &material.texture, error)) return false;
        if (!ReadColor(json, "tint", &material.tint, error)) return false;
        *out = material;
        return true;
    }

    if (!ReadColor(json, "baseColor", &material.tint, error)) return false;
    if (!ReadTexture(json, "baseColorTexture", &material.texture, error)) return false;
    if (!ReadNumber(json, "metallic", &material.metallic, error)) return false;
    if (!ReadNumber(json, "roughness", &material.roughness, error)) return false;
    if (!ReadTexture(json, "metallicRoughnessTexture", &material.metallicRoughnessTexture, error)) return false;
    if (!ReadTexture(json, "normalTexture", &material.normalTexture, error)) return false;
    if (!ReadNumber(json, "normalStrength", &material.normalStrength, error)) return false;
    if (!ReadTexture(json, "occlusionTexture", &material.occlusionTexture, error)) return false;
    if (!ReadNumber(json, "occlusionStrength", &material.occlusionStrength, error)) return false;
    if (!ReadColor(json, "emissive", &material.emissive, error)) return false;
    if (!ReadNumber(json, "emissiveIntensity", &material.emissiveIntensity, error)) return false;
    if (!ReadTexture(json, "emissiveTexture", &material.emissiveTexture, error)) return false;
    if (!ReadNumber(json, "alphaCutoff", &material.alphaCutoff, error)) return false;

    if (const auto mode = json.find("alphaMode"); mode != json.end()) {
        const std::string* name = mode->is_string() ? &mode->get_ref<const std::string&>() : nullptr;
        if (name && *name == "opaque")    material.alphaMode = MaterialAlphaMode::Opaque;
        else if (name && *name == "mask") material.alphaMode = MaterialAlphaMode::Mask;
        else return Fail(error, "\"alphaMode\" must be \"opaque\" or \"mask\"");
    }

    const char* badField = nullptr;
    if (!IsValidMaterial(material, &badField))
        return Fail(error, std::string("\"") + badField + "\" is out of range");

    *out = material;
    return true;
}

std::string WriteMaterialSource(const MaterialSource& material) {
    // Written by hand, not json.dump(): a fixed key order and layout keep
    // diffs of material files to the line that changed. Always version 2,
    // always every key, so the file shows what can be set
    std::string text = "{\n";
    auto line = [&text](const char* key, const std::string& value, const bool last = false) {
        text += std::string("  \"") + key + "\": " + value + (last ? "\n" : ",\n");
    };
    line("format", "\"noxmat\"");
    line("version", std::to_string(NOXMAT_SOURCE_VERSION));
    line("baseColor", ColorText(material.tint));
    line("baseColorTexture", TextureText(material.texture));
    line("metallic", FloatText(material.metallic));
    line("roughness", FloatText(material.roughness));
    line("metallicRoughnessTexture", TextureText(material.metallicRoughnessTexture));
    line("normalTexture", TextureText(material.normalTexture));
    line("normalStrength", FloatText(material.normalStrength));
    line("occlusionTexture", TextureText(material.occlusionTexture));
    line("occlusionStrength", FloatText(material.occlusionStrength));
    line("emissive", ColorText(material.emissive));
    line("emissiveIntensity", FloatText(material.emissiveIntensity));
    line("emissiveTexture", TextureText(material.emissiveTexture));
    line("alphaMode", std::string("\"") + AlphaModeName(material.alphaMode) + "\"");
    line("alphaCutoff", FloatText(material.alphaCutoff), true);
    text += "}\n";
    return text;
}

// ── CookMaterial ───────────────────────────────────────────────────────────

bool CookMaterial(const char* src, const AssetID id, const char* dst) {
    if (!src || !dst) return false;

    std::ifstream file(src, std::ios::binary);
    if (!file) {
        Log::Error("[cooker] cannot open '{}'", src);
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();

    MaterialSource material;
    std::string    error;
    if (!ParseMaterialSource(text.str(), &material, &error)) {
        Log::Error("[cooker] '{}': {}", src, error);
        return false;
    }

    return WriteCookedMaterial(material, id, dst);
}

bool WriteCookedMaterial(const MaterialSource& material, const AssetID id, const char* dst) {
    if (!dst) return false;
    NoxMatFile cooked{};
    cooked.magic   = NOX_MAT_MAGIC;
    cooked.version = NOX_MAT_VERSION;
    cooked.id      = id;
    MaterialToCooked(material, cooked);
    if (!WriteFileAtomic(dst, &cooked, sizeof(cooked))) {
        Log::Error("[cooker] cannot write '{}'", dst);
        return false;
    }
    return true;
}

bool CookByType(const AssetType type, const char* src, const AssetID id, const char* dst) {
    switch (type) {
        case AssetType::Mesh:     return CookMesh(src, id, dst);
        case AssetType::Texture:  return CookTexture(src, id, dst); // import settings from <src>.meta
        case AssetType::Material: return CookMaterial(src, id, dst);
        case AssetType::Model:
            // A model has no single cooked file: each of its sub-assets is
            // cooked on its own (CookModelSubAsset), or all at once (CookModel)
            Log::Error("[cooker] '{}': a model is cooked per sub-asset, not to one file", src ? src : "");
            return false;
        case AssetType::Environment: return CookEnvironment(src, id, dst); // settings from <src>.meta
        case AssetType::Skeleton:
        case AssetType::AnimationClip:
            // Sub-assets of a model: cooked by CookModelSubAsset, never on their own
            break;
    }
    Log::Error("[cooker] '{}': unknown asset type {}", src ? src : "", static_cast<uint32_t>(type));
    return false;
}

// ── UUID-based cooking ─────────────────────────────────────────────────────

namespace {
    bool EndsWithI(const char* str, const char* suffix) {
        const size_t strLength    = strlen(str);
        const size_t suffixLength = strlen(suffix);
        return suffixLength <= strLength && _stricmp(str + strLength - suffixLength, suffix) == 0;
    }

    std::string IdText(const AssetID id) {
        char text[AssetID::kStringSize];
        id.ToString(text, sizeof(text));
        return text;
    }
}

bool AssetTypeFromSourcePath(const char* sourcePath, AssetType* out) {
    if (!sourcePath || !out) return false;
    if (EndsWithI(sourcePath, ".obj")) {
        *out = AssetType::Mesh;
        return true;
    }
    if (EndsWithI(sourcePath, ".png") || EndsWithI(sourcePath, ".jpg") ||
        EndsWithI(sourcePath, ".jpeg") || EndsWithI(sourcePath, ".tga")) {
        *out = AssetType::Texture;
        return true;
    }
    if (EndsWithI(sourcePath, NOXMAT_SOURCE_EXTENSION)) {
        *out = AssetType::Material;
        return true;
    }
    if (EndsWithI(sourcePath, ".gltf") || EndsWithI(sourcePath, ".glb")) {
        *out = AssetType::Model;
        return true;
    }
    if (EndsWithI(sourcePath, ".hdr")) {
        *out = AssetType::Environment;
        return true;
    }
    return false;
}

bool ResolveSourceMeta(const char* src, AssetMeta* out) {
    if (!src || !out) return false;

    AssetType sourceType;
    if (!AssetTypeFromSourcePath(src, &sourceType)) {
        Log::Error("[cooker] '{}': unsupported source type (.obj .png .jpg .jpeg .tga .noxmat .gltf .glb .hdr)", src);
        return false;
    }

    char metaPath[1024];
    if (!MakeMetaPath(metaPath, sizeof(metaPath), src)) {
        Log::Error("[cooker] '{}': path too long", src);
        return false;
    }

    AssetMeta meta;
    switch (ReadMeta(metaPath, &meta)) {
        case MetaReadResult::Ok:
            if (meta.type != sourceType) {
                Log::Error("[cooker] '{}' says type '{}' but the source is a {} - fix or delete the .meta",
                           metaPath, AssetTypeName(meta.type), AssetTypeName(sourceType));
                return false;
            }
            break;

        case MetaReadResult::NotFound:
            meta.id   = AssetID::Generate();
            meta.type = sourceType;
            if (!WriteMeta(metaPath, meta)) {
                Log::Error("[cooker] '{}': could not create the .meta", metaPath);
                return false;
            }
            Log::Info("[cooker] created '{}' ({})", metaPath, IdText(meta.id));
            break;

        case MetaReadResult::Malformed:
        case MetaReadResult::UnsupportedVersion:
            // ReadMeta already logged why. Never regenerate here: the asset
            // would get a new UUID and every reference to it would break.
            Log::Error("[cooker] '{}': not cooked - the .meta needs fixing first", src);
            return false;
    }

    *out = meta;
    return true;
}

bool CookSourceFile(const char* src, const char* cookedDir, AssetID* outId) {
    if (!src || !cookedDir) return false;

    AssetMeta meta;
    if (!ResolveSourceMeta(src, &meta)) return false;

    if (meta.type == AssetType::Model) {
        // Every mesh in it; outId gets the model's own ID
        const bool ok = CookModel(src, meta, cookedDir);
        if (ok && outId) *outId = meta.id;
        return ok;
    }

    std::error_code error;
    std::filesystem::create_directories(cookedDir, error);
    if (error) {
        Log::Error("[cooker] cannot create '{}': {}", cookedDir, error.message());
        return false;
    }

    char dst[1024];
    if (!MakeCookedPath(dst, sizeof(dst), cookedDir, meta.id, meta.type)) {
        Log::Error("[cooker] '{}': cooked path too long", src);
        return false;
    }

    const bool ok = CookByType(meta.type, src, meta.id, dst);
    if (ok && outId) *outId = meta.id;
    return ok;
}

bool CollectCookSources(const char* sourceRoot, std::vector<CookSource>* out, CookAllResult* result) {
    if (!sourceRoot || !out || !result) return false;
    out->clear();

    // Error-code overloads throughout: a directory that can't be read is
    // reported and skipped, never thrown.
    std::vector<std::string> paths;
    std::error_code error;
    for (auto it = std::filesystem::recursive_directory_iterator(sourceRoot, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        std::error_code entryError; // one unreadable entry must not stop the scan
        if (!it->is_regular_file(entryError)) continue;

        std::string path = it->path().generic_string();
        AssetType type;
        if (AssetTypeFromSourcePath(path.c_str(), &type)) paths.push_back(std::move(path));
    }
    if (error) {
        Log::Error("[cooker] cannot scan '{}': {}", sourceRoot, error.message());
        return false;
    }

    // Duplicate UUIDs are found before anything is cooked: two sources with
    // the same UUID would cook to the same file, the second silently
    // overwriting the first.
    out->reserve(paths.size());
    for (std::string& path : paths) {
        AssetMeta meta;
        if (!ResolveSourceMeta(path.c_str(), &meta)) {
            ++result->failed;
            continue;
        }

        const CookSource* duplicateOf = nullptr;
        for (const CookSource& other : *out)
            if (other.meta.id == meta.id) { duplicateOf = &other; break; }

        if (duplicateOf) {
            Log::Error("[cooker] '{}' has the same UUID as '{}' ({}) - skipped. Open the project in the editor "
                       "to give the copy a new UUID.", path, duplicateOf->path, IdText(meta.id));
            ++result->duplicates;
            continue;
        }
        out->push_back({std::move(path), meta});
    }
    return true;
}

bool CookSources(const std::vector<CookSource>& sources, const char* cookedDir, CookAllResult* result) {
    if (!cookedDir || !result) return false;

    std::error_code error;
    std::filesystem::create_directories(cookedDir, error);
    if (error) {
        Log::Error("[cooker] cannot create '{}': {}", cookedDir, error.message());
        result->failed += static_cast<uint32_t>(sources.size());
        return false;
    }

    const uint32_t failedBefore = result->failed;
    for (const CookSource& source : sources) {
        // A model counts each of its sub-assets
        if (source.meta.type == AssetType::Model) {
            CookModelResult model;
            const bool      ok = CookModel(source.path.c_str(), source.meta, cookedDir, &model);
            result->cooked += model.cooked;
            result->failed += model.failed;
            if (!ok && model.failed == 0) ++result->failed; // the model itself (parse, .meta) failed
            continue;
        }
        char dst[1024];
        const bool ok = MakeCookedPath(dst, sizeof(dst), cookedDir, source.meta.id, source.meta.type) &&
                        CookByType(source.meta.type, source.path.c_str(), source.meta.id, dst);
        if (ok) ++result->cooked;
        else    ++result->failed;
    }
    return result->failed == failedBefore;
}

bool CookAll(const char* sourceRoot, const char* cookedDir, CookAllResult* outResult) {
    CookAllResult result;
    if (!sourceRoot || !cookedDir) {
        if (outResult) *outResult = result;
        return false;
    }

    std::vector<CookSource> sources;
    if (!CollectCookSources(sourceRoot, &sources, &result)) {
        if (outResult) *outResult = result;
        return false;
    }
    CookSources(sources, cookedDir, &result);

    Log::Info("[cooker] --all: {} cooked, {} failed, {} duplicate UUIDs", result.cooked, result.failed,
              result.duplicates);
    if (outResult) *outResult = result;
    return result.failed == 0 && result.duplicates == 0;
}