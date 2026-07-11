#include "obj_parser.hpp"
#include "math.hpp"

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

// A single (pos_idx, norm_idx) pair — the key for index welding.
struct WeldKey {
    int32_t posIdx;
    int32_t normIdx;
};

// Flat hash map for welding: maps WeldKey → unified vertex index.
// Open addressing with linear probing; capacity is always a power of two.
struct WeldMap {
    struct Slot {
        WeldKey key = {-1, -1};
        [[maybe_unused]] uint32_t value = 0;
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

        const auto hash = key.posIdx * 2654435761u ^ key.normIdx * 2246822519u;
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
            if (currentKey.posIdx == key.posIdx && currentKey.normIdx == key.normIdx) {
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
            const auto hash = slots[i].key.posIdx * 2654435761u ^ slots[i].key.normIdx * 2246822519u;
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

// Parse an OBJ face vertex token: "posIdx", "posIdx/uvIdx", or "posIdx/uvIdx/normIdx"
// or "posIdx//normIdx". All indices are 1-based in OBJ; we convert to 0-based here.
// Returns false if posIdx is missing.
static bool ParseFaceVertex(const char* token, int32_t& outPos, int32_t& outNorm) {
    char* end;
    const long pos = strtol(token, &end, 10);
    if (end == token) return false;
    outPos = static_cast<int32_t>(pos) - 1; // OBJ is 1-based

    outNorm = -1;
    if (*end == '/') {
        ++end;
        if (*end == '/') {
            // pos//norm
            ++end;
            if (const long norm = strtol(end, &end, 10); norm != 0) outNorm = static_cast<int32_t>(norm) - 1;
        }
        else {
            // pos/uv or pos/uv/norm — skip uv
            strtol(end, &end, 10); // consume uv index
            if (*end == '/') {
                ++end;
                if (const long norm = strtol(end, &end, 10); norm != 0) outNorm = static_cast<int32_t>(norm) - 1;
            }
        }
    }
    return true;
}

// ── ObjParser::Parse ───────────────────────────────────────────────────────

ObjParser::~ObjParser() {
    free(vertices);
    free(indices);
}

bool ObjParser::Parse(const char* path) {
    if (!path) return false;

    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") != 0 || !f) return false;

    // ── First pass: collect positions and normals ──────────────────────────
    GrowArray<Vec3Raw> positions;
    GrowArray<Vec3Raw> normals;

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

    // ── Second pass: weld and emit vertices + indices ──────────────────────
    GrowArray<Vertex> outVerts;
    GrowArray<uint32_t> outIdx;
    WeldMap weld;

    // Estimate: assume ~1.5 unique vertices per face vertex on average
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
        int32_t facePos[3] = {-1, -1, -1};
        int32_t faceNorm[3] = {-1, -1, -1};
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

            if (!ParseFaceVertex(token, facePos[tokenCount], faceNorm[tokenCount])) {
                fclose(f);
                return false;
            }
            ++tokenCount;
        }

        if (tokenCount != 3) {
            fclose(f);
            return false;
        }

        // Emit indices for this triangle
        for (auto i = 0; i < 3; ++i) {
            const int32_t pi = facePos[i];
            const int32_t ni = faceNorm[i];

            // Validate position index
            if (pi < 0 || static_cast<uint32_t>(pi) >= positions.count) {
                fclose(f);
                return false;
            }

            const WeldKey key = {pi, ni};
            uint32_t unifiedIdx = 0;
            auto isNew = false;

            if (!weld.GetOrInsert(key, outVerts.count, unifiedIdx, isNew)) {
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
                // else: normal stays zero — mesh has no normals

                v.colour = white;

                if (!outVerts.Push(v)) {
                    fclose(f);
                    return false;
                }
            }

            if (!outIdx.Push(unifiedIdx)) {
                fclose(f);
                return false;
            }
        }
    }

    fclose(f);

    if (outVerts.count == 0 || outIdx.count == 0) return false;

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
    indexCount = outIdx.count;
    return true;
}