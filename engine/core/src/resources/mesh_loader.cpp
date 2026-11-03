#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "log.hpp"

#include <cstdio>
#include <vector>

namespace MeshLoader {
    MeshHandle Load(const char* path, IRenderer* renderer, const AssetID expected,
                    std::vector<NoxSubmesh>* outSubmeshes) {
        if (!path || !renderer) return INVALID_MESH;

        // ── Open file ──────────────────────────────────────────────────────────
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return INVALID_MESH;

        // ── Read and validate header ───────────────────────────────────────────
        NoxMeshHeader header = {};
        if (fread(&header, sizeof(header), 1, f) != 1) {
            fclose(f);
            return INVALID_MESH;
        }

        if (header.magic != NOX_MESH_MAGIC) {
            fclose(f);
            return INVALID_MESH;
        }

        if (header.version != NOX_MESH_VERSION) {
            fclose(f);
            return INVALID_MESH;
        }

        if (expected.IsValid() && header.id != expected) {
            char want[AssetID::kStringSize], got[AssetID::kStringSize];
            expected.ToString(want, sizeof(want));
            header.id.ToString(got, sizeof(got));
            Log::Warning("[MeshLoader] '{}' contains asset {} but {} was requested - rejected", path, got, want);
            fclose(f);
            return INVALID_MESH;
        }

        if (header.vertexCount == 0 || header.indexCount == 0 || header.submeshCount > NOX_MESH_MAX_SUBMESHES) {
            fclose(f);
            return INVALID_MESH;
        }

        // The counts must match the file's size exactly before anything is
        // allocated: a corrupt header can't ask for gigabytes, and a short or
        // padded file is rejected up front
        const uint64_t expectedSize = sizeof(NoxMeshHeader) + uint64_t{header.submeshCount} * sizeof(NoxSubmesh) +
                                      uint64_t{header.vertexCount} * sizeof(Vertex) +
                                      uint64_t{header.indexCount} * sizeof(uint32_t);
        if (_fseeki64(f, 0, SEEK_END) != 0 || static_cast<uint64_t>(_ftelli64(f)) != expectedSize ||
            _fseeki64(f, sizeof(NoxMeshHeader), SEEK_SET) != 0) {
            fclose(f);
            return INVALID_MESH;
        }

        // ── Read and validate the submesh table ────────────────────────────────
        std::vector<NoxSubmesh> submeshes(header.submeshCount);
        if (header.submeshCount > 0 &&
            fread(submeshes.data(), sizeof(NoxSubmesh), header.submeshCount, f) != header.submeshCount) {
            fclose(f);
            return INVALID_MESH;
        }
        if (!IsValidSubmeshTable(submeshes.data(), header.submeshCount, header.indexCount)) {
            Log::Warning("[MeshLoader] '{}': invalid submesh table - rejected", path);
            fclose(f);
            return INVALID_MESH;
        }
        if (submeshes.empty()) submeshes.push_back({0, header.indexCount, INVALID_ASSET}); // the whole mesh

        // ── Read vertex and index data ─────────────────────────────────────────
        std::vector<Vertex>   vertices(header.vertexCount);
        std::vector<uint32_t> indices(header.indexCount);
        bool ok = fread(vertices.data(), sizeof(Vertex), header.vertexCount, f) == header.vertexCount;
        ok      = ok && fread(indices.data(), sizeof(uint32_t), header.indexCount, f) == header.indexCount;
        fclose(f);
        if (!ok) return INVALID_MESH;

        // ── Upload to GPU ──────────────────────────────────────────────────────
        const MeshHandle handle = renderer->UploadMesh(vertices.data(), header.vertexCount, indices.data(),
                                                       header.indexCount);
        if (handle != INVALID_MESH && outSubmeshes) *outSubmeshes = std::move(submeshes);
        return handle;
    }
} // namespace MeshLoader