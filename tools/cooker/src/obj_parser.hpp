#pragma once
#include "types.hpp"

#include <cstdint>

// ── ObjParser ──────────────────────────────────────────────────────────────
//
// Minimal OBJ parser for the asset cooker. Supports:
//   - Vertex positions  (v)
//   - Texture coordinates (vt) — V is flipped for D3D12's top-left origin
//   - Vertex normals    (vn)
//   - Triangulated faces (f) with pos, pos/uv, pos//norm or pos/uv/norm syntax
//
// Faces must be triangles; quads and n-gons are not supported.
//
// Index welding: OBJ uses separate indices per attribute. The parser
// flattens these into a single interleaved index buffer by assigning a new
// unified index for each unique (pos_idx, norm_idx, uv_idx) triple.
//
// All output vertices are packed with white colour (0xFFFFFFFF).
//
// ── Handedness ─────────────────────────────────────────────────────────────
// OBJ is right-handed, like the engine's world space: faces are wound
// counter-clockwise seen from outside, and U × V points along the normal.
// Files authored in a left-handed (Direct3D-style) convention are a mirror
// image of that. Their positions and normals are mirrored *together*, so
// comparing winding with normals can't detect it — the only visible
// difference is that every triangle's UV frame is mirrored, which renders
// textures left-right flipped.
//
// With ObjHandedness::Auto, each triangle's UV frame is classified and the
// file-wide convention is decided by an area-weighted vote. A left-handed file
// is converted by mirroring Z on positions and normals and reversing every
// triangle's corner order — this fixes the texture orientation and keeps the
// winding correct. Triangles without usable UVs don't vote; a file without
// any is assumed right-handed. The minority of triangles whose UV frame
// disagrees with the result is reported in mirroredUvTriangles — that can be
// intentional (symmetric models reuse one half of a texture), so those
// triangles are never changed.
//
// Right / Left force a convention (e.g. from a future .meta import setting
// when detection guesses wrong).
//
// ── Winding ────────────────────────────────────────────────────────────────
// After the handedness conversion, any triangle still wound against its
// authored normals is an authoring error in that triangle; its winding is
// corrected so back-face culling works, and it is counted in windingFixes.
// Without authored normals winding is kept as written.
//
// Usage:
//   ObjParser parser;
//   if (parser.Parse("cube.obj")) {
//       // parser.vertices and parser.indices are ready
//   }

enum class ObjHandedness : uint8_t {
    Auto,  // detect from the UV frames (Parse input only)
    Right, // OBJ standard
    Left,  // Direct3D-style, mirrored
};

struct ObjParser {
    // Output — valid after a successful Parse() call
    Vertex*   vertices     = nullptr;
    uint32_t* indices      = nullptr;
    uint32_t  vertexCount  = 0;
    uint32_t  indexCount   = 0;

    // Import report — valid after a successful Parse() call
    ObjHandedness handedness          = ObjHandedness::Right; // convention the file was read as (never Auto)
    bool          handednessFromData  = false; // true when Auto decided it from UV data
    uint32_t      windingFixes        = 0;     // triangles whose winding was corrected
    uint32_t      mirroredUvTriangles = 0;     // triangles whose UV frame disagrees with `handedness`

    ObjParser() = default;
    ~ObjParser();

    // Non-copyable — owns heap allocations
    ObjParser(const ObjParser&)            = delete;
    ObjParser& operator=(const ObjParser&) = delete;

    // Parse an OBJ file. Returns true on success.
    // On failure, vertices and indices remain null.
    bool Parse(const char* path, ObjHandedness mode = ObjHandedness::Auto);
};