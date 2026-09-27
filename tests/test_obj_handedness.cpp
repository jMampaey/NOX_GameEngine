#include <doctest/doctest.h>
#include "obj_parser.hpp"
#include "types.hpp"

#include <cmath>
#include <cstdio>

// ── ObjParser handedness tests ─────────────────────────────────────────────
// A left-handed OBJ must cook to exactly the same mesh as its right-handed
// equivalent. The fixtures are the editor's real assets: k_lhCube / k_lhFloor
// are the original hand-written files that rendered textures mirrored, and
// k_rhCube / k_rhFloor are their corrected, OBJ-standard versions.

namespace {

bool WriteTempFile(const char* path, const char* content) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") != 0 || !f) return false;
    fputs(content, f);
    fclose(f);
    return true;
}

// Parses an inline OBJ through a temp file (the parser reads from disk)
bool ParseText(ObjParser& parser, const char* path, const char* obj,
               const ObjHandedness mode = ObjHandedness::Auto) {
    if (!WriteTempFile(path, obj)) return false;
    const bool ok = parser.Parse(path, mode);
    remove(path);
    return ok;
}

bool Near(const float a, const float b) { return fabsf(a - b) < 1e-5f; }

bool SameVertex(const Vertex& a, const Vertex& b) {
    for (int i = 0; i < 3; ++i)
        if (!Near(a.position[i], b.position[i]) || !Near(a.normal[i], b.normal[i])) return false;
    return Near(a.uv[0], b.uv[0]) && Near(a.uv[1], b.uv[1]);
}

// Same corners in the same cyclic order — i.e. same triangle, same winding
bool SameTriangle(const ObjParser& a, const uint32_t ta, const ObjParser& b, const uint32_t tb) {
    for (uint32_t rot = 0; rot < 3; ++rot) {
        bool all = true;
        for (uint32_t i = 0; i < 3 && all; ++i)
            all = SameVertex(a.vertices[a.indices[ta * 3 + i]],
                             b.vertices[b.indices[tb * 3 + (i + rot) % 3]]);
        if (all) return true;
    }
    return false;
}

// Both meshes contain the same set of triangles (any order, any vertex order
// in the buffers). Index/vertex numbering may differ; the geometry may not.
bool SameTriangles(const ObjParser& a, const ObjParser& b) {
    if (a.indexCount != b.indexCount) return false;
    const uint32_t triCount = a.indexCount / 3;

    bool used[256] = {};
    if (triCount > 256) return false;

    for (uint32_t ta = 0; ta < triCount; ++ta) {
        bool found = false;
        for (uint32_t tb = 0; tb < triCount && !found; ++tb) {
            if (used[tb] || !SameTriangle(a, ta, b, tb)) continue;
            used[tb] = found = true;
        }
        if (!found) return false;
    }
    return true;
}

// Both meshes have the same set of corners (position + normal + UV), ignoring
// how the quad is split into triangles
bool SameVertices(const ObjParser& a, const ObjParser& b) {
    if (a.vertexCount != b.vertexCount) return false;
    for (uint32_t i = 0; i < a.vertexCount; ++i) {
        bool found = false;
        for (uint32_t j = 0; j < b.vertexCount && !found; ++j) found = SameVertex(a.vertices[i], b.vertices[j]);
        if (!found) return false;
    }
    return true;
}

void Cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Independent re-implementation of the rule the parser must satisfy: for
// every triangle with UVs, U × V points along the normal (OBJ UV space, so
// the stored D3D V is un-flipped first). Returns the number of violations.
uint32_t CountMirroredUvFrames(const ObjParser& p) {
    uint32_t mirrored = 0;
    for (uint32_t t = 0; t < p.indexCount / 3; ++t) {
        const Vertex& a = p.vertices[p.indices[t * 3 + 0]];
        const Vertex& b = p.vertices[p.indices[t * 3 + 1]];
        const Vertex& c = p.vertices[p.indices[t * 3 + 2]];

        const float e1[3] = {b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
        const float e2[3] = {c.position[0] - a.position[0], c.position[1] - a.position[1], c.position[2] - a.position[2]};
        float geo[3];
        Cross(e1, e2, geo);

        float n[3] = {a.normal[0] + b.normal[0] + c.normal[0],
                      a.normal[1] + b.normal[1] + c.normal[1],
                      a.normal[2] + b.normal[2] + c.normal[2]};
        if (Dot(n, n) < 1e-12f) { n[0] = geo[0]; n[1] = geo[1]; n[2] = geo[2]; }

        const float du1 = b.uv[0] - a.uv[0], du2 = c.uv[0] - a.uv[0];
        const float dv1 = a.uv[1] - b.uv[1], dv2 = a.uv[1] - c.uv[1]; // un-flip V
        const float uvDet = du1 * dv2 - du2 * dv1;
        if (fabsf(uvDet) < 1e-12f) continue;

        if ((uvDet > 0.f) != (Dot(geo, n) > 0.f)) ++mirrored;
    }
    return mirrored;
}

// Every triangle is wound along its authored normals (what culling needs)
bool AllWoundAlongNormals(const ObjParser& p) {
    for (uint32_t t = 0; t < p.indexCount / 3; ++t) {
        const Vertex& a = p.vertices[p.indices[t * 3 + 0]];
        const Vertex& b = p.vertices[p.indices[t * 3 + 1]];
        const Vertex& c = p.vertices[p.indices[t * 3 + 2]];

        const float e1[3] = {b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
        const float e2[3] = {c.position[0] - a.position[0], c.position[1] - a.position[1], c.position[2] - a.position[2]};
        float geo[3];
        Cross(e1, e2, geo);
        const float n[3] = {a.normal[0] + b.normal[0] + c.normal[0],
                            a.normal[1] + b.normal[1] + c.normal[1],
                            a.normal[2] + b.normal[2] + c.normal[2]};
        if (Dot(geo, n) < 0.f) return false;
    }
    return true;
}

// ── Fixtures ───────────────────────────────────────────────────────────────

// editor/assets/cube.obj after the fix — OBJ standard
constexpr const char* k_rhCube =
    "v -0.5  0.5 -0.5\n" "v  0.5  0.5 -0.5\n" "v  0.5 -0.5 -0.5\n" "v -0.5 -0.5 -0.5\n"
    "v -0.5  0.5  0.5\n" "v  0.5  0.5  0.5\n" "v  0.5 -0.5  0.5\n" "v -0.5 -0.5  0.5\n"
    "vt 0.0 1.0\n" "vt 1.0 1.0\n" "vt 1.0 0.0\n" "vt 0.0 0.0\n"
    "vn 0 0 -1\n" "vn 0 0 1\n" "vn -1 0 0\n" "vn 1 0 0\n" "vn 0 1 0\n" "vn 0 -1 0\n"
    "f 2/1/1 3/4/1 4/3/1\n" "f 2/1/1 4/3/1 1/2/1\n"
    "f 5/1/2 8/4/2 7/3/2\n" "f 5/1/2 7/3/2 6/2/2\n"
    "f 1/1/3 4/4/3 8/3/3\n" "f 1/1/3 8/3/3 5/2/3\n"
    "f 6/1/4 7/4/4 3/3/4\n" "f 6/1/4 3/3/4 2/2/4\n"
    "f 1/1/5 5/4/5 6/3/5\n" "f 1/1/5 6/3/5 2/2/5\n"
    "f 8/1/6 4/4/6 3/3/6\n" "f 8/1/6 3/3/6 7/2/6\n";

// The original editor/assets/cube.obj — consistent, but left-handed
constexpr const char* k_lhCube =
    "v -0.5  0.5 -0.5\n" "v  0.5  0.5 -0.5\n" "v  0.5 -0.5 -0.5\n" "v -0.5 -0.5 -0.5\n"
    "v -0.5  0.5  0.5\n" "v  0.5  0.5  0.5\n" "v  0.5 -0.5  0.5\n" "v -0.5 -0.5  0.5\n"
    "vt 0.0 1.0\n" "vt 1.0 1.0\n" "vt 1.0 0.0\n" "vt 0.0 0.0\n"
    "vn 0 0 -1\n" "vn 0 0 1\n" "vn -1 0 0\n" "vn 1 0 0\n" "vn 0 1 0\n" "vn 0 -1 0\n"
    "f 1/1/1 2/2/1 3/3/1\n" "f 1/1/1 3/3/1 4/4/1\n"
    "f 6/1/2 5/2/2 8/3/2\n" "f 6/1/2 8/3/2 7/4/2\n"
    "f 5/1/3 1/2/3 4/3/3\n" "f 5/1/3 4/3/3 8/4/3\n"
    "f 2/1/4 6/2/4 7/3/4\n" "f 2/1/4 7/3/4 3/4/4\n"
    "f 5/1/5 6/2/5 2/3/5\n" "f 5/1/5 2/3/5 1/4/5\n"
    "f 4/1/6 3/2/6 7/3/6\n" "f 4/1/6 7/3/6 8/4/6\n";

// editor/assets/floor.obj after the fix
constexpr const char* k_rhFloor =
    "v -5.0 0.0 -5.0\n" "v 5.0 0.0 -5.0\n" "v 5.0 0.0 5.0\n" "v -5.0 0.0 5.0\n"
    "vt 0.0 5.0\n" "vt 5.0 5.0\n" "vt 5.0 0.0\n" "vt 0.0 0.0\n"
    "vn 0 1 0\n"
    "f 1/1/1 4/4/1 3/3/1\n" "f 1/1/1 3/3/1 2/2/1\n";

// The original editor/assets/floor.obj — left-handed UVs AND wound against
// its normal, so it needs both the conversion and the winding fallback
constexpr const char* k_lhFloor =
    "v -5.0 0.0 -5.0\n" "v 5.0 0.0 -5.0\n" "v 5.0 0.0 5.0\n" "v -5.0 0.0 5.0\n"
    "vt 0.0 0.0\n" "vt 5.0 0.0\n" "vt 5.0 5.0\n" "vt 0.0 5.0\n"
    "vn 0 1 0\n"
    "f 1/1/1 2/2/1 3/3/1\n" "f 1/1/1 3/3/1 4/4/1\n";

// A right-handed 2x2 quad (area 4) plus one small triangle (area 0.5) whose
// UVs are mirrored on purpose — the majority must win, the minority is kept
constexpr const char* k_mostlyRightOneMirrored =
    "v 0 0 0\n" "v 2 0 0\n" "v 2 2 0\n" "v 0 2 0\n"
    "v 3 0 0\n" "v 4 0 0\n" "v 3 1 0\n"
    "vt 0 0\n" "vt 1 0\n" "vt 1 1\n" "vt 0 1\n"
    "vn 0 0 1\n"
    "f 1/1/1 2/2/1 3/3/1\n" "f 1/1/1 3/3/1 4/4/1\n"
    "f 5/2/1 6/1/1 7/3/1\n"; // U runs right-to-left: mirrored

// Normals only — nothing to detect handedness from
constexpr const char* k_noUvs =
    "v 1 0 0\n" "v 0 1 0\n" "v -1 0 0\n"
    "vn 0 0 1\n"
    "f 1//1 2//1 3//1\n";

// UVs but no normals, with U running right-to-left — detection falls back to
// comparing UV winding with position winding
constexpr const char* k_mirroredNoNormals =
    "v 0 0 0\n" "v 1 0 0\n" "v 0 1 0\n"
    "vt 1 0\n" "vt 0 0\n" "vt 1 1\n"
    "f 1/1 2/2 3/3\n";

} // namespace

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("ObjParser handedness") {

    TEST_CASE("Right-handed cube is read as authored") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_rh_cube.obj", k_rhCube));

        CHECK(p.handedness == ObjHandedness::Right);
        CHECK(p.handednessFromData);
        CHECK(p.windingFixes == 0);
        CHECK(p.mirroredUvTriangles == 0);
        CHECK(CountMirroredUvFrames(p) == 0);
        CHECK(AllWoundAlongNormals(p));

        // First corner of the first face is v2 = (0.5, 0.5, -0.5), not mirrored
        CHECK(p.vertices[0].position[2] == doctest::Approx(-0.5f));
    }

    TEST_CASE("Left-handed cube is detected and converted") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_lh_cube.obj", k_lhCube));

        CHECK(p.handedness == ObjHandedness::Left);
        CHECK(p.handednessFromData);
        CHECK(p.windingFixes == 0);         // consistent file — conversion alone fixes it
        CHECK(p.mirroredUvTriangles == 0);  // every triangle agreed
        CHECK(CountMirroredUvFrames(p) == 0);
        CHECK(AllWoundAlongNormals(p));

        // First corner of the first face is v1 = (-0.5, 0.5, -0.5), mirrored to +0.5
        CHECK(p.vertices[0].position[2] == doctest::Approx(0.5f));
    }

    TEST_CASE("Converted left-handed cube is identical to the right-handed cube") {
        ObjParser lh, rh;
        REQUIRE(ParseText(lh, "hand_lh_cube2.obj", k_lhCube));
        REQUIRE(ParseText(rh, "hand_rh_cube2.obj", k_rhCube));

        CHECK(lh.vertexCount == rh.vertexCount);
        CHECK(SameTriangles(lh, rh));
    }

    TEST_CASE("Left-handed floor with broken winding: converted and winding corrected") {
        ObjParser lh, rh;
        REQUIRE(ParseText(lh, "hand_lh_floor.obj", k_lhFloor));
        REQUIRE(ParseText(rh, "hand_rh_floor.obj", k_rhFloor));

        CHECK(lh.handedness == ObjHandedness::Left);
        CHECK(lh.windingFixes == 2);
        CHECK(AllWoundAlongNormals(lh));
        CHECK(CountMirroredUvFrames(lh) == 0);

        CHECK(rh.handedness == ObjHandedness::Right);
        CHECK(rh.windingFixes == 0);

        // The two files split the quad along different diagonals, so compare
        // corners: every position must carry the same UV and normal
        CHECK(SameVertices(lh, rh));
    }

    TEST_CASE("A minority of mirrored-UV triangles doesn't flip the file") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_minority.obj", k_mostlyRightOneMirrored));

        CHECK(p.handedness == ObjHandedness::Right);
        CHECK(p.mirroredUvTriangles == 1);
        CHECK(CountMirroredUvFrames(p) == 1); // reported, not "fixed"
        CHECK(p.windingFixes == 0);
    }

    TEST_CASE("Forced Right keeps a left-handed file as authored") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_force_right.obj", k_lhCube, ObjHandedness::Right));

        CHECK(p.handedness == ObjHandedness::Right);
        CHECK_FALSE(p.handednessFromData);
        CHECK(p.mirroredUvTriangles == 12);   // all of them disagree with the forced convention
        CHECK(CountMirroredUvFrames(p) == 12);
        CHECK(p.vertices[0].position[2] == doctest::Approx(-0.5f)); // not mirrored
    }

    TEST_CASE("Forced Left mirrors a right-handed file") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_force_left.obj", k_rhCube, ObjHandedness::Left));

        CHECK(p.handedness == ObjHandedness::Left);
        CHECK_FALSE(p.handednessFromData);
        CHECK(p.vertices[0].position[2] == doctest::Approx(0.5f)); // mirrored
        CHECK(p.windingFixes == 0);    // mirroring reverses the corner order too
        CHECK(AllWoundAlongNormals(p));
        CHECK(CountMirroredUvFrames(p) == 12);
    }

    TEST_CASE("Mesh without UVs can't be detected and is read as right-handed") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_no_uvs.obj", k_noUvs));

        CHECK(p.handedness == ObjHandedness::Right);
        CHECK_FALSE(p.handednessFromData);
        CHECK(p.mirroredUvTriangles == 0);
        CHECK(p.vertices[0].position[0] == doctest::Approx(1.f));
    }

    TEST_CASE("Mesh without normals compares UV winding with position winding") {
        ObjParser p;
        REQUIRE(ParseText(p, "hand_no_normals.obj", k_mirroredNoNormals));

        CHECK(p.handedness == ObjHandedness::Left);
        CHECK(p.handednessFromData);
        CHECK(p.windingFixes == 0); // no normals → winding can't be judged
        CHECK(CountMirroredUvFrames(p) == 0);
    }
}