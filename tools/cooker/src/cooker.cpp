#include "cooker.hpp"
#include "obj_parser.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"
#include "log.hpp"

#include <stb_image.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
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

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) {
        Log::Error("[cooker] cannot write '{}'", dst);
        return false;
    }

    NoxMeshHeader header{};
    header.magic       = NOX_MESH_MAGIC;
    header.version     = NOX_MESH_VERSION;
    header.vertexCount = parser.vertexCount;
    header.indexCount  = parser.indexCount;
    header.id          = id;

    bool ok = true;
    ok = ok && (fwrite(&header,         sizeof(header),   1,                  f) == 1);
    ok = ok && (fwrite(parser.vertices, sizeof(Vertex),   parser.vertexCount, f) == parser.vertexCount);
    ok = ok && (fwrite(parser.indices,  sizeof(uint32_t), parser.indexCount,  f) == parser.indexCount);
    ok = (fclose(f) == 0) && ok;

    if (!ok) {
        Log::Error("[cooker] failed to write '{}'", dst);
        return false;
    }

    Log::Info("[cooker] {} -> {} ({} verts, {} indices)", src, dst, parser.vertexCount, parser.indexCount);
    return true;
}

// ── CookTexture ────────────────────────────────────────────────────────────

bool CookTexture(const char* src, const AssetID id, const char* dst) {
    if (!src || !dst) return false;

    int width = 0, height = 0, channels = 0;
    uint8_t* pixels = stbi_load(src, &width, &height, &channels, 4);
    if (!pixels) {
        Log::Error("[cooker] stbi_load failed for '{}': {}", src, stbi_failure_reason());
        return false;
    }

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) {
        Log::Error("[cooker] cannot write '{}'", dst);
        stbi_image_free(pixels);
        return false;
    }

    NoxTexHeader header{};
    header.magic   = NOX_TEX_MAGIC;
    header.version = NOX_TEX_VERSION;
    header.width   = static_cast<uint32_t>(width);
    header.height  = static_cast<uint32_t>(height);
    header.id      = id;

    const uint64_t pixelBytes = static_cast<uint64_t>(width) * height * 4;
    bool ok = true;
    ok = ok && (fwrite(&header, sizeof(header), 1,          f) == 1);
    ok = ok && (fwrite(pixels,  1,              pixelBytes, f) == pixelBytes);
    ok = (fclose(f) == 0) && ok;
    stbi_image_free(pixels);

    if (!ok) {
        Log::Error("[cooker] failed to write '{}'", dst);
        return false;
    }

    Log::Info("[cooker] {} -> {} ({}x{} RGBA8)", src, dst, width, height);
    return true;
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
    return false;
}

bool ResolveSourceMeta(const char* src, AssetMeta* out) {
    if (!src || !out) return false;

    AssetType sourceType;
    if (!AssetTypeFromSourcePath(src, &sourceType)) {
        Log::Error("[cooker] '{}': unsupported source type (.obj .png .jpg .jpeg .tga)", src);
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

    const bool ok = meta.type == AssetType::Mesh ? CookMesh(src, meta.id, dst) : CookTexture(src, meta.id, dst);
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
                        (source.meta.type == AssetType::Mesh
                             ? CookMesh(source.path->c_str(), source.meta.id, dst)
                             : CookTexture(source.path->c_str(), source.meta.id, dst));
        if (ok) ++result.cooked;
        else    ++result.failed;
    }

    Log::Info("[cooker] --all: {} cooked, {} failed, {} duplicate UUIDs", result.cooked, result.failed,
              result.duplicates);
    if (outResult) *outResult = result;
    return result.failed == 0 && result.duplicates == 0;
}