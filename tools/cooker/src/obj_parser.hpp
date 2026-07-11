#pragma once
#include "types.hpp"

#include <cstdint>

// ── ObjParser ──────────────────────────────────────────────────────────────
//
// Minimal OBJ parser for the asset cooker. Supports:
//   - Vertex positions  (v)
//   - Vertex normals    (vn)
//   - Triangulated faces (f) with pos//norm or pos/uv/norm syntax
//
// UV indices (vt) are parsed but ignored — Vertex has no UV field yet.
// Faces must be triangles; quads and n-gons are not supported.
//
// Index welding: OBJ uses separate indices per attribute. The parser
// flattens these into a single interleaved index buffer by assigning a new
// unified index for each unique (pos_idx, norm_idx) pair encountered.
//
// All output vertices are packed with white colour (0xFFFFFFFF).
//
// Usage:
//   ObjParser parser;
//   if (parser.Parse("cube.obj")) {
//       // parser.vertices and parser.indices are ready
//   }

struct ObjParser {
    // Output — valid after a successful Parse() call
    Vertex*   vertices     = nullptr;
    uint32_t* indices      = nullptr;
    uint32_t  vertexCount  = 0;
    uint32_t  indexCount   = 0;

    ObjParser() = default;
    ~ObjParser();

    // Non-copyable — owns heap allocations
    ObjParser(const ObjParser&)            = delete;
    ObjParser& operator=(const ObjParser&) = delete;

    // Parse an OBJ file. Returns true on success.
    // On failure, vertices and indices remain null.
    bool Parse(const char* path);
};