#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "mesh_tangents.hpp"
#include "mesh_loader.hpp"
#include "cooker.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── Mesh tangent tests (PBR step 2) ────────────────────────────────────────
// MeshTangents::Generate on hand-built meshes (frame, handedness, seam
// splitting, fallbacks, bad input), then the cook -> .noxmesh v5 -> loader
// path.

namespace fs = std::filesystem;

namespace {

// A vertex in the XY plane facing +Z. u and v are as authored (V up); the
// Vertex stores V flipped, like ObjParser does
Vertex PlaneVertex(const float x, const float y, const float u, const float v) {
    Vertex out{};
    out.position[0] = x;
    out.position[1] = y;
    out.normal[2]   = 1.f;
    out.uv[0]       = u;
    out.uv[1]       = 1.f - v;
    out.colour      = 0xFFFFFFFF;
    return out;
}

float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Bitangent as the shader will build it: w * cross(n, t)
void Bitangent(const Vertex& v, float out[3]) {
    const float* n = v.normal;
    const float* t = v.tangent;
    out[0] = v.tangent[3] * (n[1] * t[2] - n[2] * t[1]);
    out[1] = v.tangent[3] * (n[2] * t[0] - n[0] * t[2]);
    out[2] = v.tangent[3] * (n[0] * t[1] - n[1] * t[0]);
}

// Every vertex: unit tangent, perpendicular to its normal, w exactly +1 or -1
void CheckValidFrames(const std::vector<Vertex>& vertices) {
    for (const Vertex& v : vertices) {
        const float nLen = std::sqrt(Dot3(v.normal, v.normal));
        CHECK(std::sqrt(Dot3(v.tangent, v.tangent)) == doctest::Approx(1.f).epsilon(1e-4));
        if (nLen > 0.f) CHECK(std::fabs(Dot3(v.tangent, v.normal)) / nLen < 1e-4f);
        CHECK((v.tangent[3] == 1.f || v.tangent[3] == -1.f));
    }
}

bool WriteText(const std::string& path, const char* text) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    const size_t size = strlen(text);
    const bool   ok   = fwrite(text, 1, size, f) == size;
    fclose(f);
    return ok;
}

// Reads a cooked mesh's header, submesh table and vertices; false if the file can't be read
bool ReadCookedMesh(const std::string& path, NoxMeshHeader& header, std::vector<Vertex>& vertices,
                    std::vector<NoxSubmesh>* submeshes = nullptr) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    bool ok = fread(&header, sizeof(header), 1, f) == 1;
    std::vector<NoxSubmesh> table;
    if (ok) {
        table.resize(header.submeshCount);
        ok = table.empty() || fread(table.data(), sizeof(NoxSubmesh), table.size(), f) == table.size();
    }
    if (ok) {
        vertices.resize(header.vertexCount);
        ok = fread(vertices.data(), sizeof(Vertex), vertices.size(), f) == vertices.size();
    }
    fclose(f);
    if (ok && submeshes) *submeshes = std::move(table);
    return ok;
}

struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(name) {
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root, error);
    }
    ~ScratchDir() {
        std::error_code error;
        fs::remove_all(root, error);
    }
    [[nodiscard]] std::string operator/(const char* child) const { return (root / child).generic_string(); }
};

const uint32_t k_quadIndices[6] = {0, 1, 2, 0, 2, 3};

} // namespace

TEST_SUITE("Mesh tangents") {

    TEST_CASE("Vertex is 52 bytes with the tangent at offset 36") {
        CHECK(sizeof(Vertex) == 52);
        CHECK(offsetof(Vertex, tangent) == 36);
    }

    TEST_CASE("A flat quad gets tangents along +U and bitangents along +V") {
        const Vertex quad[4] = {PlaneVertex(0, 0, 0, 0), PlaneVertex(1, 0, 1, 0), PlaneVertex(1, 1, 1, 1),
                                PlaneVertex(0, 1, 0, 1)};
        std::vector<Vertex>   vertices;
        std::vector<uint32_t> indices;
        REQUIRE(MeshTangents::Generate(quad, 4, k_quadIndices, 6, vertices, indices));

        CHECK(vertices.size() == 4); // nothing to split
        CHECK(indices.size() == 6);
        CheckValidFrames(vertices);
        for (const Vertex& v : vertices) {
            CHECK(v.tangent[0] == doctest::Approx(1.f)); // +U is +X
            CHECK(v.tangent[3] == 1.f);
            float b[3];
            Bitangent(v, b);
            CHECK(b[1] == doctest::Approx(1.f)); // +V (up, as authored) is +Y
        }
    }

    TEST_CASE("Mirrored UVs flip the handedness and keep the bitangent along +V") {
        // U runs right to left: the texture is mirrored on this quad
        const Vertex quad[4] = {PlaneVertex(0, 0, 1, 0), PlaneVertex(1, 0, 0, 0), PlaneVertex(1, 1, 0, 1),
                                PlaneVertex(0, 1, 1, 1)};
        std::vector<Vertex>   vertices;
        std::vector<uint32_t> indices;
        REQUIRE(MeshTangents::Generate(quad, 4, k_quadIndices, 6, vertices, indices));

        CheckValidFrames(vertices);
        for (const Vertex& v : vertices) {
            CHECK(v.tangent[0] == doctest::Approx(-1.f)); // +U is now -X
            CHECK(v.tangent[3] == -1.f);
            float b[3];
            Bitangent(v, b);
            CHECK(b[1] == doctest::Approx(1.f)); // the sign makes up for the mirror
        }
    }

    TEST_CASE("A UV mirror seam splits the shared vertices") {
        // Two halves side by side; the right half reuses the left half's UVs
        // mirrored. The middle column is shared by both halves with the same
        // UV but needs two different tangents
        //   x:  0     0.5    1
        //   u:  0      1     0
        const Vertex grid[6] = {
            PlaneVertex(0.f, 0, 0, 0), PlaneVertex(0.5f, 0, 1, 0), PlaneVertex(1.f, 0, 0, 0),
            PlaneVertex(0.f, 1, 0, 1), PlaneVertex(0.5f, 1, 1, 1), PlaneVertex(1.f, 1, 0, 1),
        };
        const uint32_t indices[12] = {0, 1, 4, 0, 4, 3,  // left half
                                      1, 2, 5, 1, 5, 4}; // right half
        std::vector<Vertex>   outVertices;
        std::vector<uint32_t> outIndices;
        REQUIRE(MeshTangents::Generate(grid, 6, indices, 12, outVertices, outIndices));

        CHECK(outVertices.size() == 8); // the 2 middle vertices are split
        REQUIRE(outIndices.size() == 12);
        CheckValidFrames(outVertices);

        // Every corner of the left half points +X, every corner of the right half -X
        for (uint32_t i = 0; i < 6; ++i) CHECK(outVertices[outIndices[i]].tangent[0] == doctest::Approx(1.f));
        for (uint32_t i = 6; i < 12; ++i) CHECK(outVertices[outIndices[i]].tangent[0] == doctest::Approx(-1.f));
    }

    TEST_CASE("The triangles keep their corners and order") {
        const Vertex quad[4] = {PlaneVertex(0, 0, 0, 0), PlaneVertex(1, 0, 1, 0), PlaneVertex(1, 1, 1, 1),
                                PlaneVertex(0, 1, 0, 1)};
        std::vector<Vertex>   vertices;
        std::vector<uint32_t> indices;
        REQUIRE(MeshTangents::Generate(quad, 4, k_quadIndices, 6, vertices, indices));
        REQUIRE(indices.size() == 6);
        for (uint32_t i = 0; i < 6; ++i) {
            CAPTURE(i);
            const Vertex& in  = quad[k_quadIndices[i]];
            const Vertex& out = vertices[indices[i]];
            CHECK(memcmp(in.position, out.position, sizeof(in.position)) == 0);
            CHECK(memcmp(in.uv, out.uv, sizeof(in.uv)) == 0);
        }
    }

    TEST_CASE("Tangents follow a tilted normal") {
        // One triangle with normals leaning away from the face normal
        Vertex tri[3] = {PlaneVertex(0, 0, 0, 0), PlaneVertex(1, 0, 1, 0), PlaneVertex(0, 1, 0, 1)};
        for (Vertex& v : tri) {
            v.normal[0] = 0.6f;
            v.normal[1] = 0.f;
            v.normal[2] = 0.8f;
        }
        const uint32_t        indices[3] = {0, 1, 2};
        std::vector<Vertex>   outVertices;
        std::vector<uint32_t> outIndices;
        REQUIRE(MeshTangents::Generate(tri, 3, indices, 3, outVertices, outIndices));
        CheckValidFrames(outVertices); // perpendicular to (0.6, 0, 0.8), not to +Z
    }

    TEST_CASE("Corners without UVs or normals still get a valid frame") {
        Vertex quad[4] = {PlaneVertex(0, 0, 0, 0), PlaneVertex(1, 0, 0, 0), PlaneVertex(1, 1, 0, 0),
                          PlaneVertex(0, 1, 0, 0)}; // every UV the same
        std::vector<Vertex>   vertices;
        std::vector<uint32_t> indices;
        REQUIRE(MeshTangents::Generate(quad, 4, k_quadIndices, 6, vertices, indices));
        CheckValidFrames(vertices);

        for (Vertex& v : quad) v.normal[2] = 0.f; // no normals at all
        REQUIRE(MeshTangents::Generate(quad, 4, k_quadIndices, 6, vertices, indices));
        CheckValidFrames(vertices);
    }

    TEST_CASE("Bad input is refused and leaves the outputs empty") {
        const Vertex quad[4] = {PlaneVertex(0, 0, 0, 0), PlaneVertex(1, 0, 1, 0), PlaneVertex(1, 1, 1, 1),
                                PlaneVertex(0, 1, 0, 1)};
        std::vector<Vertex>   vertices(3);
        std::vector<uint32_t> indices(3);

        const uint32_t outOfRange[3] = {0, 1, 4};
        CHECK_FALSE(MeshTangents::Generate(quad, 4, outOfRange, 3, vertices, indices));
        CHECK(vertices.empty());
        CHECK(indices.empty());

        CHECK_FALSE(MeshTangents::Generate(quad, 4, k_quadIndices, 5, vertices, indices)); // not whole triangles
        CHECK_FALSE(MeshTangents::Generate(quad, 0, k_quadIndices, 6, vertices, indices));
        CHECK_FALSE(MeshTangents::Generate(nullptr, 4, k_quadIndices, 6, vertices, indices));
        CHECK_FALSE(MeshTangents::Generate(quad, 4, nullptr, 6, vertices, indices));
    }
}

TEST_SUITE("Mesh tangents - cook and load") {

    TEST_CASE("CookMesh writes 52-byte vertices with unit tangents and the loader uploads them") {
        ScratchDir dir("tangents_cook");
        REQUIRE(WriteText(dir / "quad.obj",
                          "v 0 0 0\n" "v 1 0 0\n" "v 1 1 0\n" "v 0 1 0\n"
                          "vt 0 0\n" "vt 1 0\n" "vt 1 1\n" "vt 0 1\n"
                          "vn 0 0 1\n"
                          "f 1/1/1 2/2/1 3/3/1\n" "f 1/1/1 3/3/1 4/4/1\n"));

        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh((dir / "quad.obj").c_str(), id, (dir / "quad.noxmesh").c_str()));

        NoxMeshHeader           header{};
        std::vector<Vertex>     vertices;
        std::vector<NoxSubmesh> submeshes;
        REQUIRE(ReadCookedMesh(dir / "quad.noxmesh", header, vertices, &submeshes));

        CHECK(header.version == NOX_MESH_VERSION);
        CHECK(header.vertexCount == 4);
        CHECK(header.indexCount == 6);
        REQUIRE(submeshes.size() == 1);
        CHECK(submeshes[0].firstIndex == 0);
        CHECK(submeshes[0].indexCount == 6);
        CHECK(fs::file_size(dir / "quad.noxmesh") ==
              sizeof(NoxMeshHeader) + sizeof(NoxSubmesh) + 4 * 52 + 6 * sizeof(uint32_t));
        CheckValidFrames(vertices);
        for (const Vertex& v : vertices) CHECK(v.tangent[0] == doctest::Approx(1.f));

        RecordingRenderer r;
        REQUIRE(MeshLoader::Load((dir / "quad.noxmesh").c_str(), &r, id) != INVALID_MESH);
        CHECK(r.lastVertexCount == 4);
        CHECK(std::sqrt(Dot3(r.firstVertex.tangent, r.firstVertex.tangent)) == doctest::Approx(1.f));
    }
}