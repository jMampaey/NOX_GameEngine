#include "cooker.hpp"
#include "obj_parser.hpp"
#include "texture_mips.hpp"
#include "mesh_tangents.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"
#include "nox_mat.hpp"
#include "file_utils.hpp"
#include "log.hpp"

#include <stb_image.h>
#include <nlohmann/json.hpp>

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

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) {
        Log::Error("[cooker] cannot write '{}'", dst);
        return false;
    }

    NoxMeshHeader header{};
    header.magic       = NOX_MESH_MAGIC;
    header.version     = NOX_MESH_VERSION;
    header.vertexCount = vertexCount;
    header.indexCount  = indexCount;
    header.id          = id;

    bool ok = true;
    ok = ok && (fwrite(&header,         sizeof(header),   1,           f) == 1);
    ok = ok && (fwrite(vertices.data(), sizeof(Vertex),   vertexCount, f) == vertexCount);
    ok = ok && (fwrite(indices.data(),  sizeof(uint32_t), indexCount,  f) == indexCount);
    ok = (fclose(f) == 0) && ok;

    if (!ok) {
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

bool CookTexture(const char* src, const AssetID id, const char* dst, const TextureUsage usage,
                 const bool flipGreen) {
    if (!src || !dst) return false;

    int width = 0, height = 0, channels = 0;
    uint8_t* pixels = stbi_load(src, &width, &height, &channels, 4);
    if (!pixels) {
        Log::Error("[cooker] stbi_load failed for '{}': {}", src, stbi_failure_reason());
        return false;
    }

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

// ── Material source (.noxmat) ──────────────────────────────────────────────

namespace {
    bool ParseHexTint(const std::string& text, uint32_t* out) {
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
}

bool ParseMaterialSource(const std::string& text, MaterialSource* out, std::string* error) {
    if (!out) return Fail(error, "no output");

    // No exceptions out of here: the cooker runs on the watcher thread
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (json.is_discarded()) return Fail(error, "not valid JSON");
    if (!json.is_object()) return Fail(error, "expected a JSON object");

    for (auto it = json.begin(); it != json.end(); ++it) {
        const std::string& key = it.key();
        if (key != "format" && key != "version" && key != "texture" && key != "tint")
            return Fail(error, "unknown key '" + key + "'");
    }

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

    MaterialSource material;
    if (const auto texture = json.find("texture"); texture != json.end() && !texture->is_null()) {
        AssetID id;
        if (!texture->is_string() || !AssetID::FromString(texture->get_ref<const std::string&>().c_str(), &id))
            return Fail(error, "\"texture\" must be a UUID or null");
        if (!id.IsValid()) return Fail(error, "\"texture\": use null for no texture, not the zero UUID");
        material.texture = id;
    }
    if (const auto tint = json.find("tint"); tint != json.end()) {
        if (!tint->is_string() || !ParseHexTint(tint->get_ref<const std::string&>(), &material.tint))
            return Fail(error, "\"tint\" must be 8 hex digits (RRGGBBAA as packed)");
    }

    *out = material;
    return true;
}

std::string WriteMaterialSource(const MaterialSource& material) {
    // Written by hand, not json.dump(): a fixed key order and layout keep
    // diffs of material files to the line that changed
    std::string texture = "null";
    if (material.texture.IsValid()) {
        char text[AssetID::kStringSize];
        material.texture.ToString(text, sizeof(text));
        texture = std::string("\"") + text + "\"";
    }
    char tint[9];
    snprintf(tint, sizeof(tint), "%08X", material.tint);

    return std::string("{\n") +
           "  \"format\": \"noxmat\",\n"
           "  \"version\": " + std::to_string(NOXMAT_SOURCE_VERSION) + ",\n" +
           "  \"texture\": " + texture + ",\n" +
           "  \"tint\": \"" + tint + "\"\n" +
           "}\n";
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

    NoxMatFile cooked{};
    cooked.magic    = NOX_MAT_MAGIC;
    cooked.version  = NOX_MAT_VERSION;
    cooked.id       = id;
    cooked.texture  = material.texture;
    cooked.tint     = material.tint;
    cooked.reserved = 0;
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
    return false;
}

bool ResolveSourceMeta(const char* src, AssetMeta* out) {
    if (!src || !out) return false;

    AssetType sourceType;
    if (!AssetTypeFromSourcePath(src, &sourceType)) {
        Log::Error("[cooker] '{}': unsupported source type (.obj .png .jpg .jpeg .tga .noxmat)", src);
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

bool CookAll(const char* sourceRoot, const char* cookedDir, CookAllResult* outResult) {
    CookAllResult result;
    if (!sourceRoot || !cookedDir) {
        if (outResult) *outResult = result;
        return false;
    }

    // ── Collect sources ────────────────────────────────────────────────────
    // Error-code overloads throughout: a directory that can't be read is
    // reported and skipped, never thrown.
    std::vector<std::string> sources;
    std::error_code error;
    for (auto it = std::filesystem::recursive_directory_iterator(sourceRoot, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        std::error_code entryError; // one unreadable entry must not stop the scan
        if (!it->is_regular_file(entryError)) continue;

        std::string path = it->path().generic_string();
        AssetType type;
        if (AssetTypeFromSourcePath(path.c_str(), &type)) sources.push_back(std::move(path));
    }
    if (error) {
        Log::Error("[cooker] cannot scan '{}': {}", sourceRoot, error.message());
        if (outResult) *outResult = result;
        return false;
    }

    // ── Resolve metas and detect duplicate UUIDs before cooking anything ──
    // Two sources with the same UUID would cook to the same file and the
    // second would silently overwrite the first.
    struct Source {
        const std::string* path;
        AssetMeta          meta;
    };
    std::vector<Source> toCook;
    toCook.reserve(sources.size());

    for (const std::string& path : sources) {
        AssetMeta meta;
        if (!ResolveSourceMeta(path.c_str(), &meta)) {
            ++result.failed;
            continue;
        }

        const Source* duplicateOf = nullptr;
        for (const Source& other : toCook)
            if (other.meta.id == meta.id) { duplicateOf = &other; break; }

        if (duplicateOf) {
            Log::Error("[cooker] '{}' has the same UUID as '{}' ({}) - skipped. Open the project in the editor "
                       "to give the copy a new UUID.", path, *duplicateOf->path, IdText(meta.id));
            ++result.duplicates;
            continue;
        }
        toCook.push_back({&path, meta});
    }

    // ── Cook ───────────────────────────────────────────────────────────────
    std::filesystem::create_directories(cookedDir, error);
    if (error) {
        Log::Error("[cooker] cannot create '{}': {}", cookedDir, error.message());
        result.failed += static_cast<uint32_t>(toCook.size());
        if (outResult) *outResult = result;
        return false;
    }

    for (const Source& source : toCook) {
        char dst[1024];
        const bool ok = MakeCookedPath(dst, sizeof(dst), cookedDir, source.meta.id, source.meta.type) &&
                        CookByType(source.meta.type, source.path->c_str(), source.meta.id, dst);
        if (ok) ++result.cooked;
        else    ++result.failed;
    }

    Log::Info("[cooker] --all: {} cooked, {} failed, {} duplicate UUIDs", result.cooked, result.failed,
              result.duplicates);
    if (outResult) *outResult = result;
    return result.failed == 0 && result.duplicates == 0;
}