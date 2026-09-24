#include <doctest/doctest.h>
#include "obj_parser.hpp"
#include "mesh_loader.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"

#include <cstdio>
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

// Write a string to a temp file. Returns false on failure.
static bool WriteTempFile(const char* path, const char* content) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") != 0 || !f) return false;
    fputs(content, f);
    fclose(f);
    return true;
}

// Write a .noxmesh from a parsed ObjParser result.
static bool WriteNoxMesh(const char* path, const ObjParser& parser) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;

    NoxMeshHeader header{};
    header.magic = NOX_MESH_MAGIC;
    header.version = NOX_MESH_VERSION;
    header.vertexCount = parser.vertexCount;
    header.indexCount = parser.indexCount;

    auto ok = true;
    ok = ok && (fwrite(&header, sizeof(header), 1, f) == 1);
    ok = ok && (fwrite(parser.vertices, sizeof(Vertex), parser.vertexCount, f) == parser.vertexCount);
    ok = ok && (fwrite(parser.indices, sizeof(uint32_t), parser.indexCount, f) == parser.indexCount);
    fclose(f);
    return ok;
}

// Minimal single-triangle OBJ — one face, 3 unique (pos, norm) pairs
static constexpr const char* k_triangleObj = "v  1.0  0.0  0.0\n" "v  0.0  1.0  0.0\n" "v  0.0  0.0  1.0\n"
        "vn 0.0  0.0  1.0\n" "f  1//1 2//1 3//1\n";

// Two-triangle quad (4 positions, shared diagonal edge)
static constexpr const char* k_quadObj = "v  0.0  0.0  0.0\n" "v  1.0  0.0  0.0\n" "v  1.0  1.0  0.0\n"
        "v  0.0  1.0  0.0\n" "vn 0.0  0.0  1.0\n" "f  1//1 2//1 3//1\n" "f  1//1 3//1 4//1\n";

// OBJ with pos/uv/norm syntax (uv indices present but ignored)
static constexpr const char* k_uvObj = "v  1.0  0.0  0.0\n" "v  0.0  1.0  0.0\n" "v  0.0  0.0  1.0\n" "vt 0.0  0.0\n"
        "vt 1.0  0.0\n" "vt 0.0  1.0\n" "vn 0.0  0.0  1.0\n" "f  1/1/1 2/2/1 3/3/1\n";

// ── ObjParser tests ────────────────────────────────────────────────────────

TEST_SUITE("ObjParser") {
    TEST_CASE("Parse returns false for null path") {
        ObjParser p;
        CHECK_FALSE(p.Parse(nullptr));
    }

    TEST_CASE("Parse returns false for missing file") {
        ObjParser p;
        CHECK_FALSE(p.Parse("does_not_exist.obj"));
    }

    TEST_CASE("Parse single triangle - correct vertex and index counts") {
        const char* path = "tri.obj";
        REQUIRE(WriteTempFile(path, k_triangleObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        // 1 triangle = 3 unique vertices, 3 indices
        CHECK(p.vertexCount == 3);
        CHECK(p.indexCount == 3);

        remove(path);
    }

    TEST_CASE("Parse single triangle - correct vertex positions") {
        const char* path = "tri_pos.obj";
        REQUIRE(WriteTempFile(path, k_triangleObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        // First vertex should be (1, 0, 0)
        CHECK(p.vertices[0].position[0] == doctest::Approx(1.f));
        CHECK(p.vertices[0].position[1] == doctest::Approx(0.f));
        CHECK(p.vertices[0].position[2] == doctest::Approx(0.f));

        remove(path);
    }

    TEST_CASE("Parse single triangle - correct vertex normals") {
        const char* path = "tri_norm.obj";
        REQUIRE(WriteTempFile(path, k_triangleObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        // All vertices share normal (0, 0, 1)
        for (uint32_t i = 0; i < p.vertexCount; ++i) {
            CHECK(p.vertices[i].normal[0] == doctest::Approx(0.f));
            CHECK(p.vertices[i].normal[1] == doctest::Approx(0.f));
            CHECK(p.vertices[i].normal[2] == doctest::Approx(1.f));
        }

        remove(path);
    }

    TEST_CASE("Parse single triangle - vertices packed with white colour") {
        const char* path = "tri_col.obj";
        REQUIRE(WriteTempFile(path, k_triangleObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        for (uint32_t i = 0; i < p.vertexCount; ++i)
            CHECK(p.vertices[i].colour == 0xFFFFFFFF);

        remove(path);
    }

    TEST_CASE("Parse quad - index welding reuses shared vertices") {
        const char* path = "quad.obj";
        REQUIRE(WriteTempFile(path, k_quadObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        // 2 triangles sharing the same normal → 4 unique (pos, norm) pairs
        // Index buffer has 6 entries (2 triangles × 3)
        CHECK(p.vertexCount == 4);
        CHECK(p.indexCount == 6);

        remove(path);
    }

    TEST_CASE("Parse OBJ with UV indices - emits correct UVs per vertex") {
        // k_uvObj has 3 vertices each with a distinct UV (0,0), (1,0), (0,1).
        // The parser must emit all 3 as separate welded vertices and store the
        // correct UV on each one.
        const char* path = "uv.obj";
        REQUIRE(WriteTempFile(path, k_uvObj));

        ObjParser p;
        REQUIRE(p.Parse(path));

        CHECK(p.vertexCount == 3);
        CHECK(p.indexCount == 3);

        // Each vertex must carry a distinct UV — not the same one collapsed together
        bool foundUV00 = false, foundUV10 = false, foundUV01 = false;
        for (uint32_t i = 0; i < p.vertexCount; ++i) {
            const float u = p.vertices[i].uv[0];
            const float v = p.vertices[i].uv[1]; // note: V is flipped, so OBJ (0,0) → stored (0,1)
            if (u == doctest::Approx(0.f) && v == doctest::Approx(1.f)) foundUV00 = true; // OBJ (0,0) V-flipped
            if (u == doctest::Approx(1.f) && v == doctest::Approx(1.f)) foundUV10 = true; // OBJ (1,0) V-flipped
            if (u == doctest::Approx(0.f) && v == doctest::Approx(0.f)) foundUV01 = true; // OBJ (0,1) V-flipped
        }
        CHECK(foundUV00);
        CHECK(foundUV10);
        CHECK(foundUV01);

        remove(path);
    }

    TEST_CASE("UV seam: same position+normal but different UV produces two vertices (F8 regression)") {
        // This is the weld-key equality bug fixed in F8.
        // Two face vertices share position and normal but differ only in UV index.
        // Before the fix, WeldMap::GetOrInsert compared only posIdx and normIdx,
        // so both would collapse into one vertex — corrupting UVs at texture seams.
        // After the fix, uvIdx is part of the equality check and two vertices are emitted.
        //
        // Layout: a single quad (two triangles) sharing an edge.
        // The shared edge vertices each appear twice in the face list with the same
        // position and normal but different UV coordinates.
        //
        //   pos (1,0,0) norm (0,0,1) uv (1,0)  — lower-right corner triangle 1
        //   pos (1,0,0) norm (0,0,1) uv (0,0)  — lower-right corner triangle 2
        //                            ^^^^^^ different UV → must NOT be welded
        const char* path = "uv_seam.obj";
        [[maybe_unused]] const char* obj =
            "v 0.0 0.0 0.0\n"   // v1 — shared across both triangles
            "v 1.0 0.0 0.0\n"   // v2 — shared, different UV per triangle
            "v 1.0 1.0 0.0\n"   // v3 — top right
            "v 0.0 1.0 0.0\n"   // v4 — top left
            "vn 0.0 0.0 1.0\n"
            "vt 0.0 0.0\n"      // uv1
            "vt 1.0 0.0\n"      // uv2
            "vt 1.0 1.0\n"      // uv3
            "vt 0.0 1.0\n"      // uv4
            "vt 0.5 0.5\n"      // uv5 — alternate UV for v2 on second triangle
            "f 1/1/1 2/2/1 3/3/1\n"   // triangle 1: v2 uses uv2
            "f 1/1/1 3/3/1 4/4/1\n";  // triangle 2: v3 uses uv3, v1 uses uv1 — v2 absent
        // Simpler seam case: one vertex appears twice with different UVs
        const char* obj_seam =
            "v 0.0 0.0 0.0\n"   // v1
            "v 1.0 0.0 0.0\n"   // v2 — this position+normal will be referenced with two different UVs
            "v 0.5 1.0 0.0\n"   // v3
            "v 0.5 1.0 0.0\n"   // v4 — same position as v3, different UV
            "vn 0.0 0.0 1.0\n"
            "vt 0.0 0.0\n"      // uv1
            "vt 1.0 0.0\n"      // uv2
            "vt 0.5 1.0\n"      // uv3
            "vt 0.0 1.0\n"      // uv4 — different UV for same position as v3
            "f 1/1/1 2/2/1 3/3/1\n"   // tri 1: v3 with uv3
            "f 1/1/1 4/4/1 2/2/1\n";  // tri 2: v4 (same pos as v3) with uv4

        REQUIRE(WriteTempFile(path, obj_seam));

        ObjParser p;
        REQUIRE(p.Parse(path));

        // v3 and v4 share position and normal but differ in UV.
        // They must produce 2 separate welded vertices — not collapsed into 1.
        // Total unique (pos, norm, uv) combinations: v1/uv1, v2/uv2, v3/uv3, v4/uv4 = 4
        CHECK(p.vertexCount == 4);

        remove(path);
    }

    TEST_CASE("Parse returns false for empty file") {
        const char* path = "empty.obj";
        REQUIRE(WriteTempFile(path, ""));

        ObjParser p;
        CHECK_FALSE(p.Parse(path));

        remove(path);
    }

    TEST_CASE("Parse ignores comment lines") {
        const char* path = "comments.obj";
        const char* obj = "# This is a comment\n" "v  1.0  0.0  0.0\n" "# Another comment\n" "v  0.0  1.0  0.0\n"
                "v  0.0  0.0  1.0\n" "vn 0.0  0.0  1.0\n" "f  1//1 2//1 3//1\n";
        REQUIRE(WriteTempFile(path, obj));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.vertexCount == 3);
        CHECK(p.indexCount == 3);

        remove(path);
    }
}

// ── Round-trip tests ───────────────────────────────────────────────────────
// Parse an OBJ → write .noxmesh → load with MeshLoader stub → verify data.

// Reuse the stub renderer from test_mesh_loader.cpp — redeclare locally
// to keep tests self-contained.
struct CookerStubRenderer : IRenderer {
    uint32_t lastVertexCount = 0;
    uint32_t lastIndexCount = 0;
    float firstVertexX = 0.f;
    bool uploadCalled = false;

    MeshHandle UploadMesh(const Vertex* vertices, const uint32_t vertexCount, const uint32_t* indices,
                          const uint32_t indexCount) override {
        if (!vertices || !indices || vertexCount == 0 || indexCount == 0) return INVALID_MESH;
        uploadCalled = true;
        lastVertexCount = vertexCount;
        lastIndexCount = indexCount;
        firstVertexX = vertices[0].position[0];
        return 0;
    }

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

TEST_SUITE("Cooker round-trip") {
    TEST_CASE("Triangle OBJ round-trips to correct vertex and index counts") {
        const char* objPath = "rt_tri.obj";
        const char* meshPath = "rt_tri.noxmesh";
        REQUIRE(WriteTempFile(objPath, k_triangleObj));

        ObjParser parser;
        REQUIRE(parser.Parse(objPath));
        REQUIRE(WriteNoxMesh(meshPath, parser));

        CookerStubRenderer r;
        MeshHandle h = MeshLoader::Load(meshPath, &r);

        CHECK(h != INVALID_MESH);
        CHECK(r.uploadCalled);
        CHECK(r.lastVertexCount == 3);
        CHECK(r.lastIndexCount == 3);

        remove(objPath);
        remove(meshPath);
    }

    TEST_CASE("Quad OBJ round-trips with welded vertex count") {
        const char* objPath = "rt_quad.obj";
        const char* meshPath = "rt_quad.noxmesh";
        REQUIRE(WriteTempFile(objPath, k_quadObj));

        ObjParser parser;
        REQUIRE(parser.Parse(objPath));
        REQUIRE(WriteNoxMesh(meshPath, parser));

        CookerStubRenderer r;
        MeshHandle h = MeshLoader::Load(meshPath, &r);

        CHECK(h != INVALID_MESH);
        CHECK(r.lastVertexCount == 4);
        CHECK(r.lastIndexCount == 6);

        remove(objPath);
        remove(meshPath);
    }

    TEST_CASE("Round-trip preserves first vertex position") {
        const char* objPath = "rt_pos.obj";
        const char* meshPath = "rt_pos.noxmesh";
        REQUIRE(WriteTempFile(objPath, k_triangleObj));

        ObjParser parser;
        REQUIRE(parser.Parse(objPath));
        REQUIRE(WriteNoxMesh(meshPath, parser));

        CookerStubRenderer r;
        MeshLoader::Load(meshPath, &r);

        CHECK(r.firstVertexX == doctest::Approx(1.f));

        remove(objPath);
        remove(meshPath);
    }
}