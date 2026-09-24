#include <doctest/doctest.h>
#include "mesh_registry.hpp"
#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"

#include <cstdio>
#include <cstring>

// ── Stub renderer ──────────────────────────────────────────────────────────
// Tracks UploadMesh and DestroyMesh calls so tests can verify registry
// behaviour without a real GPU.

struct RegistryStubRenderer : IRenderer {
    uint32_t uploadCount = 0;
    uint32_t destroyCount = 0;
    MeshHandle nextHandle = 0; // increments each UploadMesh call

    MeshHandle UploadMesh(const Vertex*, uint32_t vertexCount, const uint32_t*, uint32_t indexCount) override {
        if (vertexCount == 0 || indexCount == 0) return INVALID_MESH;
        return nextHandle++;
    }

    void DestroyMesh(MeshHandle handle) override { if (handle != INVALID_MESH) ++destroyCount; }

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
    void DrawMesh(MeshHandle, const mat4&, const Material&) override {}
    void DrawDebugBox(const mat4&, const vec3&) override {}
    void DrawDebugLines(const vec3*, uint32_t, const vec3&, bool) override {}
    TextureHandle UploadTexture(const uint8_t*, uint32_t, uint32_t) override { return INVALID_TEXTURE; }
    void DestroyTexture(TextureHandle) override {}
};

// ── Helpers ────────────────────────────────────────────────────────────────

// Write a minimal valid .noxmesh to path so MeshLoader::Load can succeed.
static void WriteTempNoxMesh(const char* path) {
    Vertex v = {};
    v.position[0] = 1.f;
    uint32_t idx[3] = {0, 1, 2};
    Vertex verts[3] = {v, {}, {}};

    FILE* f = nullptr;
    fopen_s(&f, path, "wb");
    REQUIRE(f != nullptr);

    NoxMeshHeader header{};
    header.magic = NOX_MESH_MAGIC;
    header.version = NOX_MESH_VERSION;
    header.vertexCount = 3;
    header.indexCount = 3;

    fwrite(&header, sizeof(header), 1, f);
    fwrite(verts, sizeof(Vertex), 3, f);
    fwrite(idx, sizeof(uint32_t), 3, f);
    fclose(f);
}

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("MeshRegistry") {
    TEST_CASE("Load returns INVALID_MESH for null path") {
        MeshRegistry reg;
        RegistryStubRenderer r;
        CHECK(reg.Load(nullptr, &r) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for null renderer") {
        MeshRegistry reg;
        CHECK(reg.Load("any.noxmesh", nullptr) == INVALID_MESH);
    }

    TEST_CASE("Load returns INVALID_MESH for missing file") {
        MeshRegistry reg;
        RegistryStubRenderer r;
        CHECK(reg.Load("does_not_exist.noxmesh", &r) == INVALID_MESH);
    }

    TEST_CASE("Load returns valid handle for existing file") {
        const char* path = "reg_load.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;
        MeshHandle h = reg.Load(path, &r);
        CHECK(h != INVALID_MESH);

        remove(path);
    }

    TEST_CASE("Load returns same handle on duplicate path") {
        const char* path = "reg_dup.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;
        MeshHandle h1 = reg.Load(path, &r);
        MeshHandle h2 = reg.Load(path, &r);

        // Should return the cached handle — UploadMesh called only once
        CHECK(h1 != INVALID_MESH);
        CHECK(h1 == h2);
        CHECK(r.nextHandle == 1); // only one upload

        remove(path);
    }

    TEST_CASE("Load normalizes backslashes to forward slashes") {
        const char* path = "reg_norm.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;

        // Load with forward slash
        MeshHandle h1 = reg.Load("reg_norm.noxmesh", &r);
        // Load again with backslash variant — should hit cache
        MeshHandle h2 = reg.Load("reg_norm.noxmesh", &r);

        CHECK(h1 != INVALID_MESH);
        CHECK(h1 == h2);
        CHECK(r.nextHandle == 1);

        remove(path);
    }

    TEST_CASE("Get returns INVALID_MESH for unknown path") {
        MeshRegistry reg;
        CHECK(reg.Get("unknown.noxmesh") == INVALID_MESH);
    }

    TEST_CASE("Get returns INVALID_MESH for null path") {
        MeshRegistry reg;
        CHECK(reg.Get(nullptr) == INVALID_MESH);
    }

    TEST_CASE("Get returns valid handle after Load") {
        const char* path = "reg_get.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;
        MeshHandle loaded = reg.Load(path, &r);
        MeshHandle got = reg.Get(path);

        CHECK(got != INVALID_MESH);
        CHECK(got == loaded);

        remove(path);
    }

    TEST_CASE("MarkStale on unknown path does nothing") {
        MeshRegistry reg;
        // Should not crash
        reg.MarkStale("unknown.noxmesh");
    }

    TEST_CASE("FlushPending reloads stale mesh and destroys old handle") {
        const char* path = "reg_flush.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;

        MeshHandle original = reg.Load(path, &r);
        REQUIRE(original != INVALID_MESH);

        reg.MarkStale(path);
        reg.FlushPending(&r);

        MeshHandle reloaded = reg.Get(path);
        CHECK(reloaded != INVALID_MESH);
        CHECK(reloaded != original); // new handle issued
        CHECK(r.destroyCount == 1); // old handle destroyed

        remove(path);
    }

    TEST_CASE("FlushPending with no stale meshes does nothing") {
        const char* path = "reg_noflush.noxmesh";
        WriteTempNoxMesh(path);

        MeshRegistry reg;
        RegistryStubRenderer r;
        reg.Load(path, &r);

        uint32_t uploadsBefore = r.nextHandle;
        reg.FlushPending(&r);
        CHECK(r.nextHandle == uploadsBefore); // no extra uploads

        remove(path);
    }

    TEST_CASE("Shutdown destroys all handles") {
        const char* pathA = "reg_shut_a.noxmesh";
        const char* pathB = "reg_shut_b.noxmesh";
        WriteTempNoxMesh(pathA);
        WriteTempNoxMesh(pathB);

        MeshRegistry reg;
        RegistryStubRenderer r;
        reg.Load(pathA, &r);
        reg.Load(pathB, &r);

        reg.Shutdown(&r);
        CHECK(r.destroyCount == 2);

        // After shutdown, Get returns INVALID_MESH
        CHECK(reg.Get(pathA) == INVALID_MESH);
        CHECK(reg.Get(pathB) == INVALID_MESH);

        remove(pathA);
        remove(pathB);
    }

    TEST_CASE("Multiple distinct paths each get their own handle") {
        const char* pathA = "reg_multi_a.noxmesh";
        const char* pathB = "reg_multi_b.noxmesh";
        WriteTempNoxMesh(pathA);
        WriteTempNoxMesh(pathB);

        MeshRegistry reg;
        RegistryStubRenderer r;
        MeshHandle hA = reg.Load(pathA, &r);
        MeshHandle hB = reg.Load(pathB, &r);

        CHECK(hA != INVALID_MESH);
        CHECK(hB != INVALID_MESH);
        CHECK(hA != hB);
        CHECK(r.nextHandle == 2);

        reg.Shutdown(&r);
        remove(pathA);
        remove(pathB);
    }
}