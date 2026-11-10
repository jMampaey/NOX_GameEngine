#include "model_cook.hpp"
#include "cooker.hpp"
#include "gltf_parser.hpp"
#include "mesh_tangents.hpp"
#include "model_import.hpp"
#include "model_anim.hpp"
#include "log.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <utility>

namespace {

    void SetError(std::string* error, std::string text) {
        if (error) *error = std::move(text);
    }

    // The upper 3x3 of a row-vector transform: rows are the images of X, Y, Z
    struct Basis {
        float a[3][3];
    };

    Basis Upper3x3(const mat4& m) {
        Basis b{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) b.a[r][c] = m.m[r][c];
        return b;
    }

    float Determinant(const Basis& b) {
        const auto& a = b.a;
        return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
               a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    }

    // For row vectors n' = n * (A^-1)^T, and (A^-1)^T = cofactor(A) / det(A)
    Basis NormalMatrix(const Basis& b, const float det) {
        const auto& a = b.a;
        Basis       n{};
        n.a[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / det;
        n.a[0][1] = -(a[1][0] * a[2][2] - a[1][2] * a[2][0]) / det;
        n.a[0][2] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / det;
        n.a[1][0] = -(a[0][1] * a[2][2] - a[0][2] * a[2][1]) / det;
        n.a[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det;
        n.a[1][2] = -(a[0][0] * a[2][1] - a[0][1] * a[2][0]) / det;
        n.a[2][0] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det;
        n.a[2][1] = -(a[0][0] * a[1][2] - a[0][2] * a[1][0]) / det;
        n.a[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det;
        return n;
    }

    // v * B (row vector), in place
    void Apply(const Basis& b, float v[3]) {
        const float x = v[0], y = v[1], z = v[2];
        for (int c = 0; c < 3; ++c) v[c] = x * b.a[0][c] + y * b.a[1][c] + z * b.a[2][c];
    }

    void Normalize3(float v[3]) {
        const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (length > 1e-20f)
            for (int i = 0; i < 3; ++i) v[i] /= length;
    }

    bool IsFinite(const mat4& m) {
        for (const auto& row : m.m)
            for (const float value : row)
                if (!std::isfinite(value)) return false;
        return true;
    }

    std::string MetaPathOf(const char* source) { return std::string(source) + ".meta"; }

    const ImportedMesh* FindMesh(const ImportedScene& scene, const std::string& key) {
        for (const ImportedMesh& mesh : scene.meshes)
            if (mesh.key == key) return &mesh;
        return nullptr;
    }

    bool CookOne(const ImportedMesh& mesh, const ModelImportSettings& settings, const std::vector<AssetID>& materials,
                 const char* source, const AssetID id, const char* dst) {
        ModelMeshData data;
        std::string   error;
        if (!BuildModelMesh(mesh, settings, &data, &error, &materials)) {
            Log::Error("[cooker] '{}' {}: {}", source, mesh.key, error);
            return false;
        }
        if (!WriteNoxMesh(dst, id, data.vertices, data.indices, data.submeshes)) {
            Log::Error("[cooker] failed to write '{}'", dst);
            return false;
        }
        Log::Info("[cooker] {} {} -> {} ({} verts, {} indices, {} submeshes, {} tangents)", source, mesh.key, dst,
                  data.vertices.size(), data.indices.size(), data.submeshes.size(),
                  data.tangentsFromFile ? "file" : "MikkTSpace");
        return true;
    }

    void LogWarnings(const char* source, const ImportedScene& scene) {
        for (const std::string& warning : scene.warnings) Log::Warning("[cooker] '{}': {}", source, warning);
    }
}

bool BuildModelMesh(const ImportedMesh& mesh, const ModelImportSettings& settings, ModelMeshData* out,
                    std::string* error, const std::vector<AssetID>* materialIds) {
    if (!out) return false;
    if (mesh.primitives.empty()) {
        SetError(error, "has no primitives");
        return false;
    }
    if (!IsFinite(mesh.transform) || !std::isfinite(settings.scale) || !(settings.scale > 0.f)) {
        SetError(error, "its transform or the import scale is not finite and positive");
        return false;
    }

    const Basis basis = Upper3x3(mesh.transform);
    const float det   = Determinant(basis);
    if (!(std::fabs(det) > 1e-12f)) {
        SetError(error, "its node transform is singular (a zero scale on some axis)");
        return false;
    }
    const Basis normalMatrix = NormalMatrix(basis, det);
    const bool  mirrored     = det < 0.f;

    // ── 1. One buffer, one submesh per primitive ───────────────────────────
    ModelMeshData data;
    bool          allTangents = true;
    for (const ImportedPrimitive& primitive : mesh.primitives) {
        const auto base  = static_cast<uint32_t>(data.vertices.size());
        const auto first = static_cast<uint32_t>(data.indices.size());
        data.vertices.insert(data.vertices.end(), primitive.vertices.begin(), primitive.vertices.end());
        for (const uint32_t index : primitive.indices) data.indices.push_back(base + index);
        const bool    hasMaterial = materialIds && primitive.material >= 0 &&
                                 primitive.material < static_cast<int32_t>(materialIds->size());
        const AssetID material    = hasMaterial ? (*materialIds)[static_cast<size_t>(primitive.material)] : INVALID_ASSET;
        data.submeshes.push_back({first, static_cast<uint32_t>(primitive.indices.size()), material});
        allTangents = allTangents && primitive.hasTangents;
    }

    // ── 2. Bake the node transform and the import scale ────────────────────
    const mat4& m = mesh.transform;
    for (Vertex& v : data.vertices) {
        const float x = v.position[0], y = v.position[1], z = v.position[2];
        for (int c = 0; c < 3; ++c)
            v.position[c] = (x * m.m[0][c] + y * m.m[1][c] + z * m.m[2][c] + m.m[3][c]) * settings.scale;

        Apply(normalMatrix, v.normal);
        Normalize3(v.normal);

        Apply(basis, v.tangent);
        Normalize3(v.tangent);
        if (mirrored) v.tangent[3] = -v.tangent[3];
    }
    if (mirrored)
        for (size_t t = 0; t + 2 < data.indices.size(); t += 3) std::swap(data.indices[t + 1], data.indices[t + 2]);

    // ── 3. Tangents ────────────────────────────────────────────────────────
    data.tangentsFromFile = allTangents && settings.tangents == ModelTangents::Auto;
    if (!data.tangentsFromFile) {
        std::vector<Vertex>   vertices;
        std::vector<uint32_t> indices;
        if (!MeshTangents::Generate(data.vertices.data(), static_cast<uint32_t>(data.vertices.size()),
                                    data.indices.data(), static_cast<uint32_t>(data.indices.size()), vertices,
                                    indices)) {
            SetError(error, "tangent generation failed");
            return false;
        }
        data.vertices = std::move(vertices);
        data.indices  = std::move(indices); // same triangles in the same order: the ranges still hold
    }

    if (!IsValidSubmeshTable(data.submeshes.data(), static_cast<uint32_t>(data.submeshes.size()),
                             static_cast<uint32_t>(data.indices.size()))) {
        SetError(error, "too many primitives for one mesh (" + std::to_string(data.submeshes.size()) + ", at most " +
                            std::to_string(NOX_MESH_MAX_SUBMESHES) + ")");
        return false;
    }

    *out = std::move(data);
    return true;
}

bool WriteNoxMesh(const char* dst, const AssetID id, const std::vector<Vertex>& vertices,
                  const std::vector<uint32_t>& indices, const std::vector<NoxSubmesh>& submeshes) {
    if (!dst || vertices.empty() || indices.empty()) return false;
    const auto vertexCount  = static_cast<uint32_t>(vertices.size());
    const auto indexCount   = static_cast<uint32_t>(indices.size());
    const auto submeshCount = static_cast<uint32_t>(submeshes.size());
    if (!IsValidSubmeshTable(submeshes.data(), submeshCount, indexCount)) return false;

    NoxMeshHeader header{};
    header.magic        = NOX_MESH_MAGIC;
    header.version      = NOX_MESH_VERSION;
    header.vertexCount  = vertexCount;
    header.indexCount   = indexCount;
    header.id           = id;
    header.submeshCount = submeshCount;

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) return false;
    bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
    ok = ok && (submeshCount == 0 || fwrite(submeshes.data(), sizeof(NoxSubmesh), submeshCount, f) == submeshCount);
    ok = ok && fwrite(vertices.data(), sizeof(Vertex), vertexCount, f) == vertexCount;
    ok = ok && fwrite(indices.data(), sizeof(uint32_t), indexCount, f) == indexCount;
    return fclose(f) == 0 && ok;
}

namespace {
    // One sub-asset from an already parsed scene: the dispatch shared by
    // CookModelSubAsset (one) and CookModel (all)
    bool CookEntry(const ImportedScene& scene, const ModelMetaData& data, const SubAssetEntry& entry,
                   const char* source, const char* dst) {
        const std::string label = MakeSubAssetPath(source, entry.key);
        switch (entry.type) {
            case AssetType::Mesh: {
                const ImportedMesh* mesh = FindMesh(scene, entry.key);
                if (!mesh) break;
                return CookOne(*mesh, data.settings, ModelMaterialIds(scene, data), source, entry.id, dst);
            }
            case AssetType::Texture: {
                const ImportedImage* image = FindModelImage(scene, entry.key);
                if (!image) break;
                return CookTextureFromMemory(image->bytes.data(), image->bytes.size(), label.c_str(), entry.id, dst,
                                             entry.usage, entry.flipGreen);
            }
            case AssetType::Material: {
                MaterialData material;
                if (!BuildModelMaterial(source, scene, data, entry.key, &material)) break;
                if (!WriteCookedMaterial(material, entry.id, dst)) return false;
                Log::Info("[cooker] {} -> {}", label, dst);
                return true;
            }
            case AssetType::Skeleton:      return CookModelSkeleton(scene, data, entry, label.c_str(), dst);
            case AssetType::AnimationClip: return CookModelClip(scene, data, entry, label.c_str(), dst);
            case AssetType::Model: break;
        }
        Log::Error("[cooker] '{}' has no {} '{}' any more", source, AssetTypeName(entry.type), entry.key);
        return false;
    }
}

bool CookModelSubAsset(const char* source, const std::string& key, const AssetID id, const char* dst) {
    if (!source || !dst) return false;

    ModelMetaData data;
    std::string   error;
    if (ReadModelMeta(MetaPathOf(source).c_str(), &data, &error) == SubAssetReadResult::Malformed) {
        Log::Error("[cooker] '{}.meta': {} - not cooked", source, error);
        return false;
    }
    const SubAssetEntry* known = data.Find(key);
    if (!known) {
        Log::Error("[cooker] '{}.meta' lists no sub-asset '{}'", source, key);
        return false;
    }
    SubAssetEntry entry = *known;
    entry.id            = id;

    ImportedScene scene;
    if (!ParseGltfFile(source, &scene, &error)) {
        Log::Error("[cooker] cannot read '{}': {}", source, error);
        return false;
    }
    return CookEntry(scene, data, entry, source, dst);
}

bool CookModelMesh(const char* source, const std::string& key, const AssetID id, const char* dst) {
    if (!source || !dst) return false;

    ModelMetaData data;
    std::string   error;
    if (ReadModelMeta(MetaPathOf(source).c_str(), &data, &error) == SubAssetReadResult::Malformed) {
        Log::Error("[cooker] '{}.meta': {} - not cooked", source, error);
        return false;
    }

    ImportedScene scene;
    if (!ParseGltfFile(source, &scene, &error)) {
        Log::Error("[cooker] cannot read '{}': {}", source, error);
        return false;
    }

    const ImportedMesh* mesh = FindMesh(scene, key);
    if (!mesh) {
        Log::Error("[cooker] '{}' has no mesh '{}' any more", source, key);
        return false;
    }
    return CookOne(*mesh, data.settings, ModelMaterialIds(scene, data), source, id, dst);
}

bool CookModel(const char* source, const AssetMeta& meta, const char* cookedDir, CookModelResult* result) {
    CookModelResult counts;
    auto finish = [&](const bool ok) {
        if (result) *result = counts;
        return ok;
    };
    if (!source || !cookedDir || meta.type != AssetType::Model) return finish(false);

    const std::string metaPath = MetaPathOf(source);
    ModelMetaData     data;
    std::string       error;
    const SubAssetReadResult read = ReadModelMeta(metaPath.c_str(), &data, &error);
    if (read == SubAssetReadResult::Malformed) {
        Log::Error("[cooker] '{}': {} - not cooked", metaPath, error);
        return finish(false);
    }

    ImportedScene scene;
    if (!ParseGltfFile(source, &scene, &error)) {
        Log::Error("[cooker] cannot read '{}': {}", source, error);
        return finish(false);
    }
    LogWarnings(source, scene);

    if (read != SubAssetReadResult::Ok || data.importVersion < kModelImportVersion) {
        // Never imported (or by an older import): import it now, as the scanner would
        data.container    = meta;
        data.hasSubAssets = true;

        std::vector<std::string> warnings;
        const std::filesystem::path root = std::filesystem::path(source).parent_path(); // the model's own folder
        ImportModel(root.string(), source, scene, /*firstImport=*/read != SubAssetReadResult::Ok, &data, &warnings);
        for (const std::string& warning : warnings) Log::Warning("[cooker] '{}': {}", source, warning);

        if (!WriteModelMeta(metaPath.c_str(), data)) {
            Log::Error("[cooker] '{}': could not write the sub-asset list", metaPath);
            return finish(false);
        }
    }

    std::error_code fsError;
    std::filesystem::create_directories(cookedDir, fsError);

    for (const SubAssetEntry& entry : data.subAssets) {
        char       dst[1024];
        const bool ok = MakeCookedPath(dst, sizeof(dst), cookedDir, entry.id, entry.type) &&
                        CookEntry(scene, data, entry, source, dst);
        if (ok) ++counts.cooked;
        else    ++counts.failed;
    }
    return finish(counts.failed == 0);
}