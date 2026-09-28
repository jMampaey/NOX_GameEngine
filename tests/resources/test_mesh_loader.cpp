#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>

// Renderer: the shared RecordingRenderer (tests/support/stub_renderer.hpp)

// ── Helpers ────────────────────────────────────────────────────────────────

// Write a minimal valid .noxmesh to a temp file and return the path.
// Caller must delete the file when done.
static void WriteTempMesh(const char* path, const Vertex* vertices, const uint32_t vertexCount, const uint32_t* indices,
                          const uint32_t indexCount) {
    FILE* f = nullptr;
    fopen_s(&f, path, "wb");
    REQUIRE(f != nullptr);

    NoxMeshHeader header{};
    header.magic = NOX_MESH_MAGIC;
    header.version = NOX_MESH_VERSION;
    header.vertexCount = vertexCount;
    header.indexCount = indexCount;

    fwrite(&header, sizeof(header), 1, f);
    fwrite(vertices, sizeof(Vertex), vertexCount, f);
    fwrite(indices, sizeof(uint32_t), indexCount, f);
    fclose(f);
}

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("MeshLoader") {
    TEST_CASE("Load returns INVALID_MESH for null path") {
        RecordingRenderer r;
        CHECK(MeshLoader::Load(nullptr, &r) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for null renderer") {
        CHECK(MeshLoader::Load("any.noxmesh", nullptr) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for missing file") {
        RecordingRenderer r;
        CHECK(MeshLoader::Load("does_not_exist.noxmesh", &r) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for wrong magic") {
        const char* path = "bad_magic.noxmesh";

        constexpr Vertex v = {};
        constexpr uint32_t idx = 0;

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxMeshHeader header{};
        header.magic = 0xDEADBEEF; // wrong
        header.version = NOX_MESH_VERSION;
        header.vertexCount = 1;
        header.indexCount = 1;
        fwrite(&header, sizeof(header), 1, f);
        fwrite(&v, sizeof(v), 1, f);
        fwrite(&idx, sizeof(idx), 1, f);
        fclose(f);

        RecordingRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }

    TEST_CASE("Load returns INVALID_MESH for wrong version") {
        const char* path = "bad_version.noxmesh";

        constexpr Vertex v = {};
        constexpr uint32_t idx = 0;

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxMeshHeader header{};
        header.magic = NOX_MESH_MAGIC;
        header.version = NOX_MESH_VERSION + 1; // wrong
        header.vertexCount = 1;
        header.indexCount = 1;
        fwrite(&header, sizeof(header), 1, f);
        fwrite(&v, sizeof(v), 1, f);
        fwrite(&idx, sizeof(idx), 1, f);
        fclose(f);

        RecordingRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }

    TEST_CASE("Load passes correct vertex and index counts to UploadMesh") {
        const char* path = "counts.noxmesh";

        Vertex vertices[4] = {};
        uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        WriteTempMesh(path, vertices, 4, indices, 6);

        RecordingRenderer r;
        MeshHandle h = MeshLoader::Load(path, &r);

        CHECK(h != INVALID_MESH);
        CHECK((r.meshUploads > 0));
        CHECK(r.lastVertexCount == 4);
        CHECK(r.lastIndexCount == 6);

        remove(path);
    }

    TEST_CASE("Load passes correct vertex position data to UploadMesh") {
        const char* path = "positions.noxmesh";

        Vertex vertices[3] = {};
        vertices[0].position[0] = 1.5f;
        vertices[0].position[1] = 2.5f;
        vertices[0].position[2] = 3.5f;

        uint32_t indices[3] = {0, 1, 2};
        WriteTempMesh(path, vertices, 3, indices, 3);

        RecordingRenderer r;
        MeshLoader::Load(path, &r);

        CHECK(r.firstVertex.position[0] == doctest::Approx(1.5f));
        CHECK(r.firstVertex.position[1] == doctest::Approx(2.5f));
        CHECK(r.firstVertex.position[2] == doctest::Approx(3.5f));

        remove(path);
    }

    TEST_CASE("Load passes correct index data to UploadMesh") {
        const char* path = "indices.noxmesh";

        constexpr Vertex vertices[3] = {};
        constexpr uint32_t indices[3] = {2, 1, 0};
        WriteTempMesh(path, vertices, 3, indices, 3);

        RecordingRenderer r;
        MeshLoader::Load(path, &r);

        CHECK(r.firstIndex == 2);

        remove(path);
    }

    TEST_CASE("Load returns INVALID_MESH for zero vertex count") {
        const char* path = "zero_verts.noxmesh";

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxMeshHeader header{};
        header.magic = NOX_MESH_MAGIC;
        header.version = NOX_MESH_VERSION;
        header.vertexCount = 0;
        header.indexCount = 3;
        fwrite(&header, sizeof(header), 1, f);
        fclose(f);

        RecordingRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }

    TEST_CASE("Load returns INVALID_MESH for zero index count") {
        const char* path = "zero_idx.noxmesh";

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxMeshHeader header{};
        header.magic = NOX_MESH_MAGIC;
        header.version = NOX_MESH_VERSION;
        header.vertexCount = 3;
        header.indexCount = 0;
        fwrite(&header, sizeof(header), 1, f);
        fclose(f);

        RecordingRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }
}