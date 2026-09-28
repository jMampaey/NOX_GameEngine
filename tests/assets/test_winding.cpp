#include <doctest/doctest.h>
#include "obj_parser.hpp"
#include "types.hpp"

#include <cstdio>
#include <cmath>

// ── Helpers ────────────────────────────────────────────────────────────────

static bool WriteTempFile(const char* path, const char* content) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") != 0 || !f) return false;
    fputs(content, f);
    fclose(f);
    return true;
}

// Compute geometric normal of a triangle from three vertex positions.
// Returns the cross product of edge1 x edge2 (not normalised).
static void GeometricNormal(const float* p0, const float* p1, const float* p2, float out[3]) {
    const float e1[3] = {p1[0]-p0[0], p1[1]-p0[1], p1[2]-p0[2]};
    const float e2[3] = {p2[0]-p0[0], p2[1]-p0[1], p2[2]-p0[2]};
    out[0] = e1[1]*e2[2] - e1[2]*e2[1];
    out[1] = e1[2]*e2[0] - e1[0]*e2[2];
    out[2] = e1[0]*e2[1] - e1[1]*e2[0];
}

static float Dot(const float a[3], const float b[3]) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

// ── Winding verification helpers ───────────────────────────────────────────

// Given a parsed ObjParser result, verify that every triangle's geometric
// normal points in the same hemisphere as the authored vertex normals.
// This is what D3D12 needs — geometric normal must agree with authored normal
// for back-face culling to work correctly.
static bool AllTrianglesWindedCorrectly(const ObjParser& p) {
    for (uint32_t tri = 0; tri < p.indexCount / 3; ++tri) {
        const uint32_t i0 = p.indices[tri*3 + 0];
        const uint32_t i1 = p.indices[tri*3 + 1];
        const uint32_t i2 = p.indices[tri*3 + 2];

        const float* p0 = p.vertices[i0].position;
        const float* p1 = p.vertices[i1].position;
        const float* p2 = p.vertices[i2].position;

        float geoNorm[3];
        GeometricNormal(p0, p1, p2, geoNorm);

        // Average authored normals for this triangle
        const float* n0 = p.vertices[i0].normal;
        const float* n1 = p.vertices[i1].normal;
        const float* n2 = p.vertices[i2].normal;
        const float avgN[3] = {
            (n0[0]+n1[0]+n2[0]) / 3.f,
            (n0[1]+n1[1]+n2[1]) / 3.f,
            (n0[2]+n1[2]+n2[2]) / 3.f
        };

        // Skip degenerate triangles (zero normal)
        const float len = avgN[0]*avgN[0] + avgN[1]*avgN[1] + avgN[2]*avgN[2];
        if (len < 1e-6f) continue;

        if (Dot(geoNorm, avgN) < 0.f) return false; // winding is wrong
    }
    return true;
}

// ── OBJ fixtures ───────────────────────────────────────────────────────────

// CCW triangle — geometric normal points +Z, authored normal is +Z.
// Cooker should keep winding as-is (dot > 0).
static constexpr const char* k_ccwTriangle =
    "v  1.0  0.0  0.0\n"
    "v  0.0  1.0  0.0\n"
    "v -1.0  0.0  0.0\n"
    "vn 0.0  0.0  1.0\n"
    "f  1//1 2//1 3//1\n";

// CW triangle — same positions but reversed face order.
// Geometric normal points -Z, authored normal is +Z.
// Cooker should flip winding (dot < 0).
static constexpr const char* k_cwTriangle =
    "v  1.0  0.0  0.0\n"
    "v  0.0  1.0  0.0\n"
    "v -1.0  0.0  0.0\n"
    "vn 0.0  0.0  1.0\n"
    "f  3//1 2//1 1//1\n"; // reversed order = CW

// Floor plane — two triangles, normal pointing +Y, both authored clockwise
// seen from above. Both should end up CCW when viewed from above.
static constexpr const char* k_floorPlane =
    "v -1.0  0.0 -1.0\n"
    "v  1.0  0.0 -1.0\n"
    "v  1.0  0.0  1.0\n"
    "v -1.0  0.0  1.0\n"
    "vn 0.0  1.0  0.0\n"
    "f  1//1 2//1 3//1\n"
    "f  1//1 3//1 4//1\n";

// Mixed winding — first triangle CCW, second triangle CW (same normal).
// Cooker should correct only the second triangle.
static constexpr const char* k_mixedWinding =
    "v  1.0  0.0  0.0\n"
    "v  0.0  1.0  0.0\n"
    "v -1.0  0.0  0.0\n"
    "v -2.0  0.0  0.0\n"
    "vn 0.0  0.0  1.0\n"
    "f  1//1 2//1 3//1\n"   // CCW
    "f  4//1 2//1 3//1\n";  // CW (vertex order reversed relative to normal)

// No normals — cooker cannot detect winding, should parse without crashing.
static constexpr const char* k_noNormals =
    "v  1.0  0.0  0.0\n"
    "v  0.0  1.0  0.0\n"
    "v -1.0  0.0  0.0\n"
    "f  1 2 3\n";

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("ObjParser winding correction") {

    TEST_CASE("CCW triangle with correct normal is kept as-is") {
        const char* path = "wind_ccw.obj";
        REQUIRE(WriteTempFile(path, k_ccwTriangle));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.indexCount == 3);
        CHECK(AllTrianglesWindedCorrectly(p));
        CHECK(p.windingFixes == 0);

        remove(path);
    }

    TEST_CASE("CW triangle with mismatched normal is flipped to CCW") {
        const char* path = "wind_cw.obj";
        REQUIRE(WriteTempFile(path, k_cwTriangle));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.indexCount == 3);
        CHECK(AllTrianglesWindedCorrectly(p));
        CHECK(p.windingFixes == 1);
        // No UVs, so this is a winding fix, not a handedness conversion
        CHECK(p.handedness == ObjHandedness::Right);
        CHECK_FALSE(p.handednessFromData);

        remove(path);
    }

    TEST_CASE("CCW and CW triangles produce same vertex positions after correction") {
        // Both k_ccwTriangle and k_cwTriangle have the same 3 vertices.
        // After winding correction both should produce CCW output — the
        // geometric normals should agree with the authored normal.
        const char* ccwPath = "wind_ccw2.obj";
        const char* cwPath  = "wind_cw2.obj";
        REQUIRE(WriteTempFile(ccwPath, k_ccwTriangle));
        REQUIRE(WriteTempFile(cwPath,  k_cwTriangle));

        ObjParser ccw, cw;
        REQUIRE(ccw.Parse(ccwPath));
        REQUIRE(cw.Parse(cwPath));

        CHECK(AllTrianglesWindedCorrectly(ccw));
        CHECK(AllTrianglesWindedCorrectly(cw));

        // Both should have same vertex count (3 unique positions)
        CHECK(ccw.vertexCount == 3);
        CHECK(cw.vertexCount  == 3);

        remove(ccwPath);
        remove(cwPath);
    }

    TEST_CASE("Floor plane both triangles wind correctly") {
        const char* path = "wind_floor.obj";
        REQUIRE(WriteTempFile(path, k_floorPlane));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.indexCount == 6);
        CHECK(AllTrianglesWindedCorrectly(p));
        CHECK(p.windingFixes == 2); // both triangles are authored against the +Y normal

        remove(path);
    }

    TEST_CASE("Mixed winding mesh corrected to all CCW") {
        const char* path = "wind_mixed.obj";
        REQUIRE(WriteTempFile(path, k_mixedWinding));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.indexCount == 6);
        CHECK(AllTrianglesWindedCorrectly(p));
        CHECK(p.windingFixes == 1); // only the second triangle

        remove(path);
    }

    TEST_CASE("Mesh with no normals parses without crash") {
        const char* path = "wind_nonorm.obj";
        REQUIRE(WriteTempFile(path, k_noNormals));

        ObjParser p;
        REQUIRE(p.Parse(path));
        CHECK(p.vertexCount == 3);
        CHECK(p.indexCount  == 3);
        // No authored normals — winding kept as-is, no assertion about direction

        remove(path);
    }
}