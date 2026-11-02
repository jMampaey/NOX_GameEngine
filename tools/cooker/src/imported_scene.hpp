#pragma once

#include "math.hpp"
#include "types.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── ImportedScene ──────────────────────────────────────────────────────────
//
// The importer-neutral result of reading a model file (roadmap: glTF import,
// D1). A parser (gltf_parser today; ufbx or assimp later for other formats)
// fills one of these, and everything after it — cooking meshes, generating
// materials, extracting images, the scanner and the .meta — reads only this
// struct. Adding a format means writing a parser, nothing else.
//
// Conventions, the same for every parser:
//   - Vertices are in ENGINE space: right-handed, +Y up, metres, triangles
//     wound counter-clockwise seen from the front, UV origin top-left (V down,
//     as D3D samples). A parser converts whatever its format uses.
//   - Vertices are local to their mesh. The node transform to bake is in
//     ImportedMesh::transform; applying it (and the import scale) is the
//     cook's job, not the parser's.
//   - Indices into `materials` / `images` are -1 for "none".
//   - Defaults are glTF's defaults (white, metallic 1, roughness 1), so a
//     parser only overwrites what the file states.
//
// Cooker-internal: never crosses a DLL boundary, so std::vector and
// std::string are fine here.

enum class ImportedAlphaMode : uint8_t {
    Opaque,
    Mask,  // alpha test against alphaCutoff
    Blend, // not supported yet: the material importer treats it as Opaque with a warning
};

struct ImportedImage {
    std::string name;
    std::string mimeType; // "image/png", "image/jpeg", or empty when the file didn't say
    // Exactly one of these is set:
    std::string          uri;   // external file, relative to the model file, percent-decoded
    std::vector<uint8_t> bytes; // embedded (a .glb buffer view or a data: URI)
};

struct ImportedMaterial {
    std::string name;

    vec4    baseColor              = {1.f, 1.f, 1.f, 1.f}; // linear RGBA factor
    int32_t baseColorImage         = -1;
    float   metallic               = 1.f;
    float   roughness              = 1.f;
    int32_t metallicRoughnessImage = -1; // G roughness, B metallic (the engine's layout)
    int32_t normalImage            = -1;
    float   normalScale            = 1.f;
    int32_t occlusionImage         = -1; // R
    float   occlusionStrength      = 1.f;
    vec3    emissive               = {0.f, 0.f, 0.f}; // linear RGB factor
    float   emissiveStrength       = 1.f;             // KHR_materials_emissive_strength
    int32_t emissiveImage          = -1;

    ImportedAlphaMode alphaMode   = ImportedAlphaMode::Opaque;
    float             alphaCutoff = 0.5f;
    bool              doubleSided = false;
};

struct ImportedPrimitive {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;  // triangle list, CCW
    int32_t               material    = -1;
    bool                  hasTangents = false; // tangents came from the file (else zero: the cook generates them)
};

struct ImportedMesh {
    std::string name; // as in the file; may be empty
    // Stable key for the .meta sub-asset list (D2): "mesh:<name>", or
    // "mesh#<index>" when the name is empty or not unique in the file.
    std::string key;
    std::vector<ImportedPrimitive> primitives;

    // World transform of the first node that instances this mesh (D5),
    // row-vector convention like Math::TRS (p' = p * M). Identity when no
    // node uses the mesh.
    mat4     transform     = Math::Identity();
    uint32_t instanceCount = 0; // nodes that use this mesh; only the first one's transform is baked
};

struct ImportedScene {
    std::vector<ImportedMesh>     meshes;
    std::vector<ImportedMaterial> materials;
    std::vector<ImportedImage>    images;

    // Present in the file but not imported yet (Skeletal animation reads them)
    uint32_t skinCount      = 0;
    uint32_t animationCount = 0;

    // Things that were skipped or approximated. The import still succeeded;
    // the caller decides how to report them (the cooker logs them once).
    std::vector<std::string> warnings;
};