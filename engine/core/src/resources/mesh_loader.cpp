#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "log.hpp"

#include <cstdio>
#include <cstdlib>

namespace MeshLoader {
    MeshHandle Load(const char* path, IRenderer* renderer, const AssetID expected) {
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

        if (header.vertexCount == 0 || header.indexCount == 0) {
            fclose(f);
            return INVALID_MESH;
        }

        // ── Allocate CPU buffers ───────────────────────────────────────────────
        auto* vertices = static_cast<Vertex*>(malloc(header.vertexCount * sizeof(Vertex)));
        auto* indices = static_cast<uint32_t*>(malloc(header.indexCount * sizeof(uint32_t)));

        if (!vertices || !indices) {
            free(vertices);
            free(indices);
            fclose(f);
            return INVALID_MESH;
        }

        // ── Read vertex and index data ─────────────────────────────────────────
        auto ok = true;
        ok = ok && (fread(vertices, sizeof(Vertex), header.vertexCount, f) == header.vertexCount);
        ok = ok && (fread(indices, sizeof(uint32_t), header.indexCount, f) == header.indexCount);
        fclose(f);

        if (!ok) {
            free(vertices);
            free(indices);
            return INVALID_MESH;
        }

        // ── Upload to GPU ──────────────────────────────────────────────────────
        const MeshHandle handle = renderer->UploadMesh(vertices, header.vertexCount, indices, header.indexCount);

        free(vertices);
        free(indices);

        return handle;
    }
} // namespace MeshLoader