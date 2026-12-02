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
//   - Matrices use the engine's row-vector convention (p' = p * M).
//   - Quaternions are (x, y, z, w) in a vec4, unit length.
//   - Indices into `materials` / `images` / `skins` are -1 for "none".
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

// Up to four joint influences of one vertex (Skeletal animation, D2). After
// parsing, `joints` index the mesh's skin's `joints` list (already in its
// parents-first order), `weights` sum to 1, and an unused slot has joint 0
// and weight 0. Quantising to uint8 / unorm8 is the cook's job.
struct ImportedSkinWeights {
    uint16_t joints[4]  = {0, 0, 0, 0};
    float    weights[4] = {1.f, 0.f, 0.f, 0.f};
};

struct ImportedPrimitive {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;  // triangle list, CCW
    int32_t               material    = -1;
    bool                  hasTangents = false; // tangents came from the file (else zero: the cook generates them)
    // One entry per vertex when the mesh is skinned (ImportedMesh::skin >= 0),
    // else empty
    std::vector<ImportedSkinWeights> skin;
};

struct ImportedMesh {
    std::string name; // as in the file; may be empty
    // Stable key for the .meta sub-asset list (D2): "mesh:<name>", or
    // "mesh#<index>" when the name is empty or not unique in the file.
    std::string key;
    std::vector<ImportedPrimitive> primitives;

    // World transform of the first node that instances this mesh (D5),
    // row-vector convention like Math::TRS (p' = p * M). Identity when no
    // node uses the mesh — and for a skinned mesh, whose node transform glTF
    // ignores: its vertices are already in the space the inverse bind
    // matrices expect.
    mat4     transform     = Math::Identity();
    uint32_t instanceCount = 0; // nodes that use this mesh; only the first one's transform is baked

    // The skin of the first node that instances this mesh, or -1 (static)
    int32_t skin = -1;
};

// ── Skins ──────────────────────────────────────────────────────────────────

struct ImportedJoint {
    std::string name;       // the joint node's name; may be empty
    uint32_t    node   = 0; // glTF node index: what animation channels target
    int32_t     parent = -1; // index in the skin's `joints`, always lower than this joint's; -1 = a root

    mat4 inverseBind = Math::Identity(); // model (bind) space -> joint space

    // The node's local transform at rest (the bind pose when the file has no
    // animation playing): relative to `parent`, or for a root joint relative
    // to ImportedSkin::rootTransform
    vec3 translation = {0.f, 0.f, 0.f};
    vec4 rotation    = {0.f, 0.f, 0.f, 1.f};
    vec3 scale       = {1.f, 1.f, 1.f};
};

struct ImportedSkin {
    std::string name;
    // Stable key (D1): "skeleton:<name>", or "skeleton#<index>" when the name
    // is empty or not unique in the file
    std::string key;

    // Parents first: joints[i].parent < i for every joint
    std::vector<ImportedJoint> joints;

    // World transform of the nodes above the root joints that are not joints
    // themselves (Blender's "Armature" node, often scaled by 0.01). Identity
    // when the roots have no such parent.
    mat4 rootTransform = Math::Identity();
};

// ── Animations ─────────────────────────────────────────────────────────────

enum class ImportedInterpolation : uint8_t { Step, Linear, CubicSpline };
enum class ImportedChannelPath : uint8_t { Translation, Rotation, Scale };

// One animated property of one node, as stored in the file. Resampling to
// fixed frames (D3) is the cook's job.
struct ImportedChannel {
    uint32_t              node          = 0; // glTF node index (ImportedJoint::node)
    ImportedChannelPath   path          = ImportedChannelPath::Translation;
    ImportedInterpolation interpolation = ImportedInterpolation::Linear;

    std::vector<float> times; // seconds, non-decreasing
    // components() floats per key (3, or 4 for a rotation); CubicSpline has
    // three such groups per key: in-tangent, value, out-tangent
    std::vector<float> values;

    [[nodiscard]] uint32_t Components() const { return path == ImportedChannelPath::Rotation ? 4u : 3u; }
};

struct ImportedAnimation {
    std::string name;
    // Stable key (D1): "anim:<name>", or "anim#<index>" when the name is
    // empty or not unique in the file
    std::string key;

    std::vector<ImportedChannel> channels;
    float start = 0.f; // first key time over all channels
    float end   = 0.f; // last key time over all channels
};

struct ImportedScene {
    std::vector<ImportedMesh>      meshes;
    std::vector<ImportedMaterial>  materials;
    std::vector<ImportedImage>     images;
    std::vector<ImportedSkin>      skins;
    std::vector<ImportedAnimation> animations;

    // How many the file has (a skipped skin or animation is still counted)
    uint32_t skinCount      = 0;
    uint32_t animationCount = 0;

    // Things that were skipped or approximated. The import still succeeded;
    // the caller decides how to report them (the cooker logs them once).
    std::vector<std::string> warnings;
};