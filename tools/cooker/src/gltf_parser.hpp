#pragma once

#include "imported_scene.hpp"

#include <cstddef>
#include <string>

// ── glTF parser ────────────────────────────────────────────────────────────
//
// Reads a .gltf or .glb file into an ImportedScene (roadmap: glTF import,
// step 1; skins and animations: Skeletal animation, step 1), using cgltf
// (cgltf_impl.cpp holds the implementation).
//
// What is read:
//   - Meshes: every TRIANGLES primitive — POSITION (required), NORMAL,
//     TANGENT, TEXCOORD_0, COLOR_0, JOINTS_0 / WEIGHTS_0 — and its indices
//     (or 0..n-1 when the primitive has none). Other primitive modes are
//     skipped with a warning. A primitive without normals gets flat normals
//     (the glTF rule), which un-welds its vertices (and their weights).
//   - Materials: metallic-roughness PBR, normal, occlusion, emissive (with
//     KHR_materials_emissive_strength), alpha mode and cutoff, double-sided.
//     Spec-gloss materials keep only their diffuse colour and texture.
//   - Images: external URIs (relative to the file, percent-decoded) and
//     embedded images (.glb buffer views and data: URIs) as bytes.
//   - The world transform of the first node instancing each mesh, found by
//     walking the default scene depth-first, then any node outside it. If
//     that node has a skin, the mesh is skinned by it and its transform is
//     identity (glTF ignores a skinned mesh's node transform).
//   - Skins: joints reordered parents first, with names, glTF node index,
//     inverse bind matrix and rest-pose TRS; the world transform of the
//     non-joint node above the roots (rootTransform). A skinned mesh's joint
//     indices are remapped to that order and its weights normalised; a
//     vertex with no weight, or a primitive without JOINTS_0, is bound to
//     the root joint. Only the first 4 influences (JOINTS_0) are read.
//   - Animations: translation / rotation / scale channels as stored (STEP,
//     LINEAR or CUBICSPLINE keys), targeting glTF node indices. Resampling
//     to fixed frames is the cook's job.
//
// Coordinate system (D4): glTF is right-handed, +Y up, metres, CCW front
// faces and top-left UV origin — exactly the engine's space — so nothing is
// converted. In particular V is NOT flipped (the OBJ parser does flip it,
// because OBJ's UV origin is bottom-left).
//
// Not read: cameras, lights, morph targets (and their weight animations),
// texture coordinate sets other than 0, KHR_texture_transform, JOINTS_1 /
// WEIGHTS_1 (warnings name each one that is used).
//
// Failure: the file can't be read or parsed, fails cgltf_validate (an
// accessor out of the buffer's bounds, ...), or REQUIRES an extension the
// geometry can't be read without (Draco, meshopt). `out` is left untouched,
// and `error` (if given) says why.

// Parse a .gltf / .glb file. External buffers and images are resolved
// relative to `path`.
bool ParseGltfFile(const char* path, ImportedScene* out, std::string* error = nullptr);

// Parse a .gltf (JSON) or .glb (binary) held in memory. `basePath` is the
// path the file would have, used only to resolve external buffer URIs; null
// when every buffer is embedded (data: URIs or the .glb's BIN chunk).
bool ParseGltfMemory(const void* data, size_t size, const char* basePath, ImportedScene* out,
                     std::string* error = nullptr);