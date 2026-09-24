#include <doctest/doctest.h>
#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>

// ── Stub renderer ──────────────────────────────────────────────────────────
// Captures the last UploadMesh call so tests can inspect what MeshLoader
// actually parsed from disk. No GPU required.

struct StubRenderer : IRenderer {
    // Captured from the last UploadMesh call
    uint32_t lastVertexCount = 0;
    uint32_t lastIndexCount = 0;
    float firstVertexX = 0.f;
    float firstVertexY = 0.f;
    float firstVertexZ = 0.f;
    uint32_t firstIndex = UINT32_MAX;
    bool uploadCalled = false;

    MeshHandle UploadMesh(const Vertex* vertices, const uint32_t vertexCount, const uint32_t* indices,
                          const uint32_t indexCount) override {
        if (!vertices || !indices || vertexCount == 0 || indexCount == 0) return INVALID_MESH;

        uploadCalled = true;
        lastVertexCount = vertexCount;
        lastIndexCount = indexCount;
        firstVertexX = vertices[0].position[0];
        firstVertexY = vertices[0].position[1];
        firstVertexZ = vertices[0].position[2];
        firstIndex = indices[0];
        return 0; // valid non-INVALID_MESH handle
    }

    // ── Unused stubs ───────────────────────────────────────────────────────
    bool Init(void*, uint32_t, uint32_t) override { return false; }
    void Shutdown() override {}
    void BeginFrame() override {}
    void Clear(float, float, float) override {}
    void BeginOffscreen() override {}
    void EndOffscreen() override {}
    bool ResizeOffscreen(uint32_t, uint32_t) override { return false; }
    void SubmitCommandList(void*) override {}
    void EndFrame() override {}
    void Resize(uint32_t, uint32_t) override {}
    [[nodiscard]] void* GetDevice() const override { return nullptr; }
    [[nodiscard]] uint32_t GetFrameIndex() const override { return 0; }
    void GetCurrentRTV(void*) const override {}
    void GetOffscreenSRV(void*, void*) const override {}
    void CopyOffscreenSRVTo(void*) const override {}
    [[nodiscard]] float GetLastGPUFrameTimeMs() const override { return 0.f; }
    void SetCamera(const mat4&, const mat4&) override {}
    void DestroyMesh(MeshHandle) override {}
    void DrawMesh(MeshHandle, const mat4&, const Material&) override {}
    void DrawDebugBox(const mat4&, const vec3&) override {}
    void DrawDebugLines(const vec3*, uint32_t, const vec3&, bool) override {}
    TextureHandle UploadTexture(const uint8_t*, uint32_t, uint32_t) override { return INVALID_TEXTURE; }
    void DestroyTexture(TextureHandle) override {}
};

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
        StubRenderer r;
        CHECK(MeshLoader::Load(nullptr, &r) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for null renderer") {
        CHECK(MeshLoader::Load("any.noxmesh", nullptr) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for missing file") {
        StubRenderer r;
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

        StubRenderer r;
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

        StubRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }

    TEST_CASE("Load passes correct vertex and index counts to UploadMesh") {
        const char* path = "counts.noxmesh";

        Vertex vertices[4] = {};
        uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        WriteTempMesh(path, vertices, 4, indices, 6);

        StubRenderer r;
        MeshHandle h = MeshLoader::Load(path, &r);

        CHECK(h != INVALID_MESH);
        CHECK(r.uploadCalled);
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

        StubRenderer r;
        MeshLoader::Load(path, &r);

        CHECK(r.firstVertexX == doctest::Approx(1.5f));
        CHECK(r.firstVertexY == doctest::Approx(2.5f));
        CHECK(r.firstVertexZ == doctest::Approx(3.5f));

        remove(path);
    }

    TEST_CASE("Load passes correct index data to UploadMesh") {
        const char* path = "indices.noxmesh";

        constexpr Vertex vertices[3] = {};
        constexpr uint32_t indices[3] = {2, 1, 0};
        WriteTempMesh(path, vertices, 3, indices, 3);

        StubRenderer r;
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

        StubRenderer r;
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

        StubRenderer r;
        CHECK(MeshLoader::Load(path, &r) == INVALID_MESH);
        remove(path);
    }
}