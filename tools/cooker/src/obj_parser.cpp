#include "obj_parser.hpp"
#include "math.hpp"
#include "log.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

// ── Internal helpers ───────────────────────────────────────────────────────

// Simple dynamic array — avoids STL across the cooker's internal code.
// T must be trivially copyable (no destructors called on resize).
template<typename T>
struct GrowArray {
    T* data = nullptr;
    uint32_t count = 0;
    uint32_t cap = 0;

    ~GrowArray() { free(data); }

    bool Push(const T& val) {
        if (count == cap) {
            const uint32_t newCap = cap == 0 ? 16 : cap * 2;
            T* newData = static_cast<T*>(realloc(data, newCap * sizeof(T)));
            if (!newData) return false;
            data = newData;
            cap = newCap;
        }
        data[count++] = val;
        return true;
    }
};

// POD wrapper for a 3-float tuple — arrays are not assignable so GrowArray
// cannot be instantiated with float[3] directly.
struct Vec3Raw {
    float x, y, z;
};

// POD wrapper for a 2-float UV pair — arrays are not assignable so GrowArray
// cannot be instantiated with float[2] directly.
struct Vec2Raw {
    float u, v;
};

// A (pos_idx, norm_idx, uv_idx) tuple — the key for index welding.
struct WeldKey {
    int32_t posIdx;
    int32_t normIdx;
    int32_t uvIdx;
};

// Flat hash map for welding: maps WeldKey → unified vertex index.
// Open addressing with linear probing; capacity is always a power of two.
struct WeldMap {
    struct Slot {
        WeldKey key = {-1, -1, -1};
        uint32_t value = 0;
        bool filled = false;
    };

    Slot* slots = nullptr;
    uint32_t cap = 0;
    uint32_t count = 0;

    ~WeldMap() { free(slots); }

    bool Init(const uint32_t initialCap) {
        // Round up to next power of two
        uint32_t c = 16;
        while (c < initialCap) c <<= 1;
        slots = static_cast<Slot*>(calloc(c, sizeof(Slot)));
        if (!slots) return false;
        cap = c;
        return true;
    }

    // Returns the existing value if the key is present, or inserts (key, newValue)
    // and returns newValue. outIsNew is set to true on insertion.
    bool GetOrInsert(const WeldKey key, const uint32_t newValue, uint32_t& outValue, bool& outIsNew) {
        // Grow at 75% load
        if (count * 4 >= cap * 3) { if (!Grow()) return false; }

        const auto hash = static_cast<uint32_t>(key.posIdx * 2654435761u ^ key.normIdx * 2246822519u ^ key.uvIdx * 2166136261u);
        uint32_t idx = hash & (cap - 1);

        for (uint32_t i = 0; i < cap; ++i) {
            auto& [currentKey, value, filled] = slots[idx];
            if (!filled) {
                currentKey = key;
                value = newValue;
                filled = true;
                outValue = newValue;
                outIsNew = true;
                ++count;
                return true;
            }
            if (currentKey.posIdx == key.posIdx && currentKey.normIdx == key.normIdx && currentKey.uvIdx == key.uvIdx) {
                outValue = value;
                outIsNew = false;
                return true;
            }
            idx = (idx + 1) & (cap - 1);
        }
        return false; // full — shouldn't happen with 75% load guard
    }

private:
    bool Grow() {
        const uint32_t newCap = cap * 2;
        Slot* newSlots = static_cast<Slot*>(calloc(newCap, sizeof(Slot)));
        if (!newSlots) return false;

        for (uint32_t i = 0; i < cap; ++i) {
            if (!slots[i].filled) continue;
            const auto hash = static_cast<uint32_t>(slots[i].key.posIdx * 2654435761u ^ slots[i].key.normIdx * 2246822519u ^ slots[i].key.uvIdx * 2166136261u);
            uint32_t idx = hash & (newCap - 1);
            while (newSlots[idx].filled) idx = (idx + 1) & (newCap - 1);
            newSlots[idx] = slots[i];
        }

        free(slots);
        slots = newSlots;
        cap = newCap;
        return true;
    }
};

// ── Math helpers ──────────────────────────────────────────────────────────

// Cross product of two 3-float vectors, result into out
static void Cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

// Dot product of two 3-float vectors
static float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ── OBJ line parsing helpers ───────────────────────────────────────────────

// Skip whitespace, return pointer past it
static const char* SkipSpaces(const char* p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

// Parse up to 3 floats separated by whitespace into out[]. Returns count parsed.
static int ParseFloats(const char* p, float out[], const int maxCount) {
    auto n = 0;
    while (n < maxCount) {
        p = SkipSpaces(p);
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#') break;
        char* end;
        out[n++] = strtof(p, &end);
        if (end == p) break;
        p = end;
    }
    return n;
}

// Parse an OBJ face vertex token: "pos", "pos/uv", "pos/uv/norm" or "pos//norm".
// All indices are 1-based in OBJ; they are converted to 0-based here.
// Missing uv/norm indices are returned as -1. Returns false if pos is missing.
static bool ParseFaceVertex(const char* token, int32_t& outPos, int32_t& outUV, int32_t& outNorm) {
    char* end;
    const long pos = strtol(token, &end, 10);
    if (end == token) return false;
    outPos = static_cast<int32_t>(pos) - 1; // OBJ is 1-based

    outUV   = -1;
    outNorm = -1;
    if (*end != '/') return true; // "pos"

    ++end;
    if (*end != '/') {
        // "pos/uv" or "pos/uv/norm"
        if (const long uv = strtol(end, &end, 10); uv != 0) outUV = static_cast<int32_t>(uv) - 1;
        if (*end != '/') return true;
    }
    ++end; // "pos//norm" or the second '/' of "pos/uv/norm"
    if (const long norm = strtol(end, &end, 10); norm != 0) outNorm = static_cast<int32_t>(norm) - 1;
    return true;
}

// ── Handedness detection and winding helpers ───────────────────────────────
//
// See obj_parser.hpp for the full explanation. In short: the relation between
// a triangle's UV winding and its position winding is the only thing that
// differs between a right-handed and a left-handed file — positions and
// normals are mirrored together, so winding-vs-normal can't tell them apart.

// Sum of the three authored vertex normals — zero when the file has none
static void TriangleNormalSum(const Vertex& a, const Vertex& b, const Vertex& c, float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = a.normal[i] + b.normal[i] + c.normal[i];
}

// Geometric normal (edge1 × edge2, not normalised) of triangle a→b→c
static void TriangleGeoNormal(const Vertex& a, const Vertex& b, const Vertex& c, float out[3]) {
    const float e1[3] = {b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
    const float e2[3] = {c.position[0] - a.position[0], c.position[1] - a.position[1], c.position[2] - a.position[2]};
    Cross(e1, e2, out);
}

enum class UvFrame { Right, Left, Unknown };

// Classifies one triangle's UV frame. Right-handed means U × V points along the
// surface normal, the OBJ convention. Uses the authored normals when present,
// otherwise the geometric normal (then it compares UV winding with position
// winding). Unknown for degenerate triangles, triangles without UVs, and
// edge-on normals — those abstain from the vote.
static UvFrame ClassifyUvFrame(const Vertex& a, const Vertex& b, const Vertex& c, float& outArea2) {
    float geo[3];
    TriangleGeoNormal(a, b, c, geo);
    outArea2 = sqrtf(Dot(geo, geo)); // twice the triangle's area
    if (outArea2 < 1e-12f) return UvFrame::Unknown;

    float n[3];
    TriangleNormalSum(a, b, c, n);
    if (Dot(n, n) < 1e-12f) { n[0] = geo[0]; n[1] = geo[1]; n[2] = geo[2]; }

    const float geoDot = Dot(geo, n);
    if (geoDot == 0.f) return UvFrame::Unknown;

    // Work in OBJ UV space (V up) — Vertex stores V already flipped for D3D
    const float du1 = b.uv[0] - a.uv[0];
    const float du2 = c.uv[0] - a.uv[0];
    const float dv1 = (1.f - b.uv[1]) - (1.f - a.uv[1]);
    const float dv2 = (1.f - c.uv[1]) - (1.f - a.uv[1]);
    const float uvDet = du1 * dv2 - du2 * dv1; // signed UV-space area ×2
    if (fabsf(uvDet) < 1e-12f) return UvFrame::Unknown;

    // Same sign: UV winding matches position winding → right-handed frame.
    // Independent of the triangle's own winding: reversing its corners flips
    // both signs, so a mis-wound triangle still votes correctly.
    return (uvDet > 0.f) == (geoDot > 0.f) ? UvFrame::Right : UvFrame::Left;
}

// True when the triangle a→b→c is wound against its authored normals.
// Without authored normals the winding can't be judged and is kept.
static bool WindingDisagrees(const Vertex& a, const Vertex& b, const Vertex& c) {
    float n[3];
    TriangleNormalSum(a, b, c, n);
    if (Dot(n, n) < 1e-12f) return false;

    float geo[3];
    TriangleGeoNormal(a, b, c, geo);
    return Dot(geo, n) < 0.f;
}

// ── ObjParser::Parse ───────────────────────────────────────────────────────

ObjParser::~ObjParser() {
    free(vertices);
    free(indices);
}

bool ObjParser::Parse(const char* path, const ObjHandedness mode) {
    handedness          = ObjHandedness::Right;
    handednessFromData  = false;
    windingFixes        = 0;
    mirroredUvTriangles = 0;

    if (!path) return false;

    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") != 0 || !f) return false;

    // ── First pass: collect positions, normals and UVs ───────────────────────
    GrowArray<Vec3Raw> positions;
    GrowArray<Vec3Raw> normals;
    GrowArray<Vec2Raw> uvs;

    // Count faces for weld map initial capacity estimate
    uint32_t faceCount = 0;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (const char* p = SkipSpaces(line); p[0] == 'v' && p[1] == ' ') {
            float vals[3] = {};
            ParseFloats(p + 2, vals, 3);
            if (!positions.Push({vals[0], vals[1], vals[2]})) {
                fclose(f);
                return false;
            }
        }
        else if (p[0] == 'v' && p[1] == 't' && p[2] == ' ') {
            float vals[2] = {};
            ParseFloats(p + 3, vals, 2);
            if (!uvs.Push({vals[0], vals[1]})) {
                fclose(f);
                return false;
            }
        }
        else if (p[0] == 'v' && p[1] == 'n' && p[2] == ' ') {
            float vals[3] = {};
            ParseFloats(p + 3, vals, 3);
            if (!normals.Push({vals[0], vals[1], vals[2]})) {
                fclose(f);
                return false;
            }
        }
        else if (p[0] == 'f' && p[1] == ' ') { ++faceCount; }
    }

    if (positions.count == 0 || faceCount == 0) {
        fclose(f);
        return false;
    }

    // ── Second pass: weld vertices, collect triangles as authored ──────────
    // Indices are not emitted yet — handedness and winding are decided below,
    // once every triangle is known.
    GrowArray<Vertex>   outVerts;
    GrowArray<uint32_t> tris; // 3 unified indices per triangle, authored order
    WeldMap weld;

    if (!weld.Init(faceCount * 3)) {
        fclose(f);
        return false;
    }

    rewind(f);
    while (fgets(line, sizeof(line), f)) {
        const char* p = SkipSpaces(line);
        if (!(p[0] == 'f' && p[1] == ' ')) continue;

        p += 2;

        // Parse exactly 3 face vertices (triangles only)
        int32_t facePos[3]  = {-1, -1, -1};
        int32_t faceNorm[3] = {-1, -1, -1};
        int32_t faceUV[3]   = {-1, -1, -1};
        auto tokenCount = 0;

        while (tokenCount < 3) {
            p = SkipSpaces(p);
            if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#') break;

            // Find end of token
            const char* tokenStart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') ++p;

            // Null-terminate a copy for parsing
            char token[64] = {};
            const auto len = static_cast<uint32_t>(p - tokenStart);
            if (len >= sizeof(token)) {
                fclose(f);
                return false;
            }
            memcpy(token, tokenStart, len);

            if (!ParseFaceVertex(token, facePos[tokenCount], faceUV[tokenCount], faceNorm[tokenCount])) {
                fclose(f);
                return false;
            }
            ++tokenCount;
        }

        if (tokenCount != 3) {
            fclose(f);
            return false;
        }

        // Weld all 3 vertices and collect unified indices
        for (auto i = 0; i < 3; ++i) {
            const int32_t pi = facePos[i];
            const int32_t ni = faceNorm[i];
            const int32_t ti = faceUV[i];

            // Validate position index
            if (pi < 0 || static_cast<uint32_t>(pi) >= positions.count) {
                fclose(f);
                return false;
            }

            const WeldKey key = {pi, ni, ti};
            auto isNew = false;
            uint32_t unified = 0;

            if (!weld.GetOrInsert(key, outVerts.count, unified, isNew)) {
                fclose(f);
                return false;
            }

            if (isNew) {
                constexpr auto white = 0xFFFFFFFF;
                Vertex v = {};
                v.position[0] = positions.data[pi].x;
                v.position[1] = positions.data[pi].y;
                v.position[2] = positions.data[pi].z;

                if (ni >= 0 && static_cast<uint32_t>(ni) < normals.count) {
                    v.normal[0] = normals.data[ni].x;
                    v.normal[1] = normals.data[ni].y;
                    v.normal[2] = normals.data[ni].z;
                }
                // else: normal stays zero

                if (ti >= 0 && static_cast<uint32_t>(ti) < uvs.count) {
                    v.uv[0] = uvs.data[ti].u;
                    v.uv[1] = 1.f - uvs.data[ti].v; // flip V — OBJ is bottom-left, D3D is top-left
                }
                // else: uv stays zero

                v.colour = white;

                if (!outVerts.Push(v)) {
                    fclose(f);
                    return false;
                }
            }

            if (!tris.Push(unified)) {
                fclose(f);
                return false;
            }
        }
    }

    fclose(f);

    const uint32_t triCount = tris.count / 3;
    if (outVerts.count == 0 || triCount == 0) return false;

    // ── Handedness ─────────────────────────────────────────────────────────
    // Area-weighted vote over every triangle's UV frame. Large triangles count
    // more, so a few slivers can't swing the result.
    float    rightArea = 0.f, leftArea = 0.f;
    uint32_t rightCount = 0, leftCount = 0;
    for (uint32_t t = 0; t < triCount; ++t) {
        float area2 = 0.f;
        const UvFrame frame = ClassifyUvFrame(outVerts.data[tris.data[t * 3 + 0]],
                                              outVerts.data[tris.data[t * 3 + 1]],
                                              outVerts.data[tris.data[t * 3 + 2]], area2);
        if (frame == UvFrame::Right) { rightArea += area2; ++rightCount; }
        else if (frame == UvFrame::Left) { leftArea += area2; ++leftCount; }
    }

    bool leftHanded = false;
    switch (mode) {
        case ObjHandedness::Auto:
            handednessFromData = (rightCount + leftCount) > 0;
            leftHanded         = leftArea > rightArea;
            break;
        case ObjHandedness::Right: leftHanded = false; break;
        case ObjHandedness::Left:  leftHanded = true;  break;
    }
    handedness          = leftHanded ? ObjHandedness::Left : ObjHandedness::Right;
    mirroredUvTriangles = leftHanded ? rightCount : leftCount; // frames against the chosen convention

    // Left-handed → right-handed: mirror across the XY plane. Negating Z on
    // positions and normals undoes the mirror; the triangle corner order is
    // reversed below because a mirror also reverses every triangle's winding.
    if (leftHanded) {
        for (uint32_t i = 0; i < outVerts.count; ++i) {
            outVerts.data[i].position[2] = -outVerts.data[i].position[2];
            outVerts.data[i].normal[2]   = -outVerts.data[i].normal[2];
        }
    }

    // ── Emit indices, correcting stray winding ─────────────────────────────
    // After the handedness conversion a consistent file has every triangle
    // wound along its normals. Anything still wound against them is an
    // authoring error in that triangle — fix it so culling works.
    GrowArray<uint32_t> outIdx;
    for (uint32_t t = 0; t < triCount; ++t) {
        uint32_t i0 = tris.data[t * 3 + 0];
        uint32_t i1 = tris.data[t * 3 + 1];
        uint32_t i2 = tris.data[t * 3 + 2];
        if (leftHanded) { const uint32_t tmp = i1; i1 = i2; i2 = tmp; }

        if (WindingDisagrees(outVerts.data[i0], outVerts.data[i1], outVerts.data[i2])) {
            const uint32_t tmp = i1; i1 = i2; i2 = tmp;
            ++windingFixes;
        }

        if (!outIdx.Push(i0) || !outIdx.Push(i1) || !outIdx.Push(i2)) return false;
    }

    // ── Report ─────────────────────────────────────────────────────────────
    if (mode == ObjHandedness::Auto) {
        if (!handednessFromData)
            Log::Debug("[cooker] {}: no usable UVs - handedness can't be detected, assuming right-handed (OBJ standard)", path);
        else if (leftHanded)
            Log::Info("[cooker] {}: left-handed file detected - converted to right-handed", path);
    }
    if (mirroredUvTriangles > 0)
        Log::Info("[cooker] {}: {} of {} triangles have mirrored UVs - fine if intentional (e.g. symmetric UV reuse)",
                  path, mirroredUvTriangles, triCount);
    if (windingFixes > 0)
        Log::Warning("[cooker] {}: {} of {} triangles were wound against their normals - winding corrected",
                     path, windingFixes, triCount);

    // ── Transfer ownership out of GrowArrays ──────────────────────────────
    // Trim to exact size
    vertices = static_cast<Vertex*>(realloc(outVerts.data, outVerts.count * sizeof(Vertex)));
    if (!vertices) return false;
    outVerts.data = nullptr; // ownership transferred

    indices = static_cast<uint32_t*>(realloc(outIdx.data, outIdx.count * sizeof(uint32_t)));
    if (!indices) {
        free(vertices);
        vertices = nullptr;
        return false;
    }
    outIdx.data = nullptr; // ownership transferred

    vertexCount = outVerts.count;
    indexCount  = outIdx.count;
    return true;
}