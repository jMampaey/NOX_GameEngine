#pragma once

#include "asset_id.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"
#include "nox_mat.hpp"
#include "types.hpp"

#include <cstdio>
#include <filesystem>
#include <string>

// ── Cooked-file helpers for tests ──────────────────────────────────────────
// Write minimal valid cooked files where a registry expects them
// ("<root>/<uuid>.noxmesh|.noxtex", header carrying the ID), so registry-level
// tests can load real files without running the cooker.

namespace TestFiles {

    // A scratch folder removed again when it goes out of scope
    struct ScratchDir {
        std::string root;
        explicit ScratchDir(const char* name) : root(name) {
            std::error_code error;
            std::filesystem::remove_all(root, error);
            std::filesystem::create_directories(root, error);
        }
        ~ScratchDir() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
        ScratchDir(const ScratchDir&)            = delete;
        ScratchDir& operator=(const ScratchDir&) = delete;
    };

    // One-triangle .noxmesh for `id`. storedId, if valid, goes in the header
    // instead — to fake a mismatched file.
    inline bool WriteCookedMesh(const std::string& root, const AssetID id, const AssetID storedId = INVALID_ASSET) {
        char path[512];
        if (!MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Mesh)) return false;

        Vertex         vertices[3] = {};
        const uint32_t indices[3]  = {0, 1, 2};

        NoxMeshHeader header{};
        header.magic       = NOX_MESH_MAGIC;
        header.version     = NOX_MESH_VERSION;
        header.vertexCount = 3;
        header.indexCount  = 3;
        header.id          = storedId.IsValid() ? storedId : id;

        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
        ok = ok && fwrite(vertices, sizeof(Vertex), 3, f) == 3;
        ok = ok && fwrite(indices, sizeof(uint32_t), 3, f) == 3;
        fclose(f);
        return ok;
    }

    // 1x1 white .noxtex for `id`
    inline bool WriteCookedTexture(const std::string& root, const AssetID id) {
        char path[512];
        if (!MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Texture)) return false;

        NoxTexHeader header{};
        header.magic   = NOX_TEX_MAGIC;
        header.version = NOX_TEX_VERSION;
        header.width   = 1;
        header.height  = 1;
        header.id      = id;
        const uint8_t pixel[4] = {255, 255, 255, 255};

        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(&header, sizeof(header), 1, f) == 1 && fwrite(pixel, 1, 4, f) == 4;
        fclose(f);
        return ok;
    }

    // A cooked material. storedId, if valid, goes in
    // the header instead — to fake a mismatched file.
    inline bool WriteCookedMaterial(const std::string& root, const AssetID id, const AssetID texture = INVALID_ASSET,
                                    const uint32_t tint = 0xFFFFFFFF, const AssetID storedId = INVALID_ASSET) {
        char path[512];
        if (!MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Material)) return false;

        NoxMatFile file{};
        file.magic   = NOX_MAT_MAGIC;
        file.version = NOX_MAT_VERSION;
        file.id      = storedId.IsValid() ? storedId : id;
        file.texture = texture;
        file.tint    = tint;

        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(&file, sizeof(file), 1, f) == 1;
        fclose(f);
        return ok;
    }

    // A version 2 cooked material with every field from data (all five texture slots).
    inline bool WriteCookedMaterial(const std::string& root, const AssetID id, const MaterialData& data) {
        char path[512];
        if (!MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Material)) return false;

        NoxMatFile file{};
        file.magic   = NOX_MAT_MAGIC;
        file.version = NOX_MAT_VERSION;
        file.id      = id;
        MaterialToCooked(data, file);

        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(&file, sizeof(file), 1, f) == 1;
        fclose(f);
        return ok;
    }

} // namespace TestFiles