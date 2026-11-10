#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "log.hpp"

#include <cstdio>
#include <vector>

namespace MeshLoader {
    namespace {
        // Closes the file on every way out
        struct File {
            FILE* f = nullptr;
            ~File() {
                if (f) fclose(f);
            }
        };

        // The header in the current layout, from either version. False for
        // anything that isn't a readable .noxmesh header.
        bool ReadHeader(FILE* f, NoxMeshHeader* header, uint64_t* headerSize) {
            uint32_t start[2] = {};
            if (fread(start, sizeof(start), 1, f) != 1 || start[0] != NOX_MESH_MAGIC) return false;
            if (_fseeki64(f, 0, SEEK_SET) != 0) return false;

            if (start[1] == NOX_MESH_VERSION) {
                *headerSize = sizeof(NoxMeshHeader);
                return fread(header, sizeof(NoxMeshHeader), 1, f) == 1;
            }
            if (start[1] == 5) { // static only: no flags, no skeleton
                NoxMeshHeaderV5 old{};
                if (fread(&old, sizeof(old), 1, f) != 1) return false;
                *header              = NoxMeshHeader{};
                header->magic        = old.magic;
                header->version      = old.version;
                header->vertexCount  = old.vertexCount;
                header->indexCount   = old.indexCount;
                header->id           = old.id;
                header->submeshCount = old.submeshCount;
                *headerSize          = sizeof(NoxMeshHeaderV5);
                return true;
            }
            return false; // older (or newer) than this engine reads
        }
    }

    MeshHandle Load(const char* path, IRenderer* renderer, const AssetID expected,
                    std::vector<NoxSubmesh>* outSubmeshes, MeshSkinInfo* outSkin) {
        if (!path || !renderer) return INVALID_MESH;

        // ── Open file ──────────────────────────────────────────────────────────
        File file;
        if (fopen_s(&file.f, path, "rb") != 0 || !file.f) return INVALID_MESH;
        FILE* f = file.f;

        // ── Read and validate header ───────────────────────────────────────────
        NoxMeshHeader header     = {};
        uint64_t      headerSize = 0;
        if (!ReadHeader(f, &header, &headerSize)) return INVALID_MESH;

        if (expected.IsValid() && header.id != expected) {
            char want[AssetID::kStringSize], got[AssetID::kStringSize];
            expected.ToString(want, sizeof(want));
            header.id.ToString(got, sizeof(got));
            Log::Warning("[MeshLoader] '{}' contains asset {} but {} was requested - rejected", path, got, want);
            return INVALID_MESH;
        }

        if (header.vertexCount == 0 || header.indexCount == 0 || header.submeshCount > NOX_MESH_MAX_SUBMESHES)
            return INVALID_MESH;

        if ((header.flags & ~NOX_MESH_FLAG_SKINNED) != 0) {
            Log::Warning("[MeshLoader] '{}': unknown flags {:#x} - rejected", path, header.flags);
            return INVALID_MESH;
        }
        const bool skinned = (header.flags & NOX_MESH_FLAG_SKINNED) != 0;
        if (skinned != header.skeleton.IsValid()) {
            Log::Warning("[MeshLoader] '{}': skinned flag and skeleton disagree - rejected", path);
            return INVALID_MESH;
        }

        // The counts must match the file's size exactly before anything is
        // allocated: a corrupt header can't ask for gigabytes, and a short or
        // padded file is rejected up front
        const uint64_t expectedSize = headerSize + uint64_t{header.submeshCount} * sizeof(NoxSubmesh) +
                                      uint64_t{header.vertexCount} * sizeof(Vertex) +
                                      uint64_t{header.indexCount} * sizeof(uint32_t) +
                                      (skinned ? uint64_t{header.vertexCount} * sizeof(NoxSkinVertex) : 0);
        if (_fseeki64(f, 0, SEEK_END) != 0 || static_cast<uint64_t>(_ftelli64(f)) != expectedSize ||
            _fseeki64(f, static_cast<int64_t>(headerSize), SEEK_SET) != 0)
            return INVALID_MESH;

        // ── Read and validate the submesh table ────────────────────────────────
        std::vector<NoxSubmesh> submeshes(header.submeshCount);
        if (header.submeshCount > 0 &&
            fread(submeshes.data(), sizeof(NoxSubmesh), header.submeshCount, f) != header.submeshCount)
            return INVALID_MESH;
        if (!IsValidSubmeshTable(submeshes.data(), header.submeshCount, header.indexCount)) {
            Log::Warning("[MeshLoader] '{}': invalid submesh table - rejected", path);
            return INVALID_MESH;
        }
        if (submeshes.empty()) submeshes.push_back({0, header.indexCount, INVALID_ASSET}); // the whole mesh

        // ── Read vertex, index and skin data ───────────────────────────────────
        std::vector<Vertex>        vertices(header.vertexCount);
        std::vector<uint32_t>      indices(header.indexCount);
        std::vector<NoxSkinVertex> skin(skinned ? header.vertexCount : 0);
        bool ok = fread(vertices.data(), sizeof(Vertex), header.vertexCount, f) == header.vertexCount;
        ok      = ok && fread(indices.data(), sizeof(uint32_t), header.indexCount, f) == header.indexCount;
        ok      = ok && (!skinned || fread(skin.data(), sizeof(NoxSkinVertex), skin.size(), f) == skin.size());
        if (!ok) return INVALID_MESH;

        for (const uint32_t index : indices)
            if (index >= header.vertexCount) {
                Log::Warning("[MeshLoader] '{}': index out of range - rejected", path);
                return INVALID_MESH;
            }
        if (skinned && !IsValidSkinStream(skin.data(), header.vertexCount)) {
            Log::Warning("[MeshLoader] '{}': invalid skin weights - rejected", path);
            return INVALID_MESH;
        }

        // ── Upload to GPU ──────────────────────────────────────────────────────
        // (the skin stream joins the upload in Skeletal animation step 4)
        const MeshHandle handle = renderer->UploadMesh(vertices.data(), header.vertexCount, indices.data(),
                                                       header.indexCount);
        if (handle == INVALID_MESH) return INVALID_MESH;
        if (outSubmeshes) *outSubmeshes = std::move(submeshes);
        if (outSkin) {
            outSkin->skeleton = skinned ? header.skeleton : INVALID_ASSET;
            outSkin->vertices = std::move(skin);
        }
        return handle;
    }
} // namespace MeshLoader