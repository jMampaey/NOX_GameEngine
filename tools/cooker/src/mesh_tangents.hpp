#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

/// @file
/// Tangent generation for the mesh cook (PBR step 2).
///
/// Pure CPU code with no file or GPU access, so the tests drive it directly.
///
/// **Convention:** MikkTSpace, the tangent space most bakers (Blender,
/// Substance, xNormal, Marmoset) use for their normal maps, so a baked map
/// reads back the way it was baked. Vertex::tangent.xyz points along +U;
/// tangent.w is the handedness (+1 or -1). The shader rebuilds the bitangent
/// as `w * cross(normal, tangent)`, which points along +V of the texture as
/// authored (V up, the OBJ / OpenGL convention) — the direction the green
/// channel of a +Y normal map encodes. Vertex::uv stores V flipped for D3D, so
/// MikkTSpace is fed `1 - v` to work in the authored frame.
///
/// **Splitting:** MikkTSpace computes one tangent per triangle corner.
/// Corners that share a vertex but end up with different tangents (a UV
/// mirror seam, a hard tangent edge) need separate vertices, so the mesh is
/// unwelded first and re-welded afterwards on the whole vertex, tangent
/// included. The vertex count can only grow, and only where it must.
///
/// **Per-vertex data the Vertex doesn't hold** (skin weights, Skeletal
/// animation): pass `outSource`. Every output vertex then comes from exactly
/// one input vertex — corners are only re-welded with corners of the same
/// input vertex — and `outSource[i]` names it, so the caller can carry its
/// own data across: `out[i] = mine[outSource[i]]`.
///
/// **Fallbacks:** for corners without a usable UV frame (no UVs, a
/// degenerate UV triangle) MikkTSpace itself picks some tangent perpendicular
/// to the normal: such a corner has no texture direction to follow. A corner
/// it gives nothing usable at all (not finite, zero length) gets any
/// perpendicular with w = +1. Every tangent is made unit length and
/// perpendicular to its normal, so every vertex leaves the cooker with a
/// valid frame.
namespace MeshTangents {

    /// Generates tangents and re-welds the mesh.
    /// @param vertices    Input vertices; their tangent fields are ignored.
    /// @param vertexCount Number of input vertices.
    /// @param indices     Triangle list, `indexCount` entries, every one < vertexCount.
    /// @param indexCount  Number of indices; a multiple of 3.
    /// @param[out] outVertices Receives the vertices, tangents filled in.
    /// @param[out] outIndices  Receives the triangle list for @p outVertices,
    ///                         same triangles in the same order.
    /// @param[out] outSource   Optional: receives, per output vertex, the input
    ///                         vertex it came from (and keeps vertices of
    ///                         different inputs apart; see the file comment).
    /// @return False for empty input, an index count that isn't a multiple of
    ///         3, or an index out of range (outputs then left empty).
    bool Generate(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices, uint32_t indexCount,
                  std::vector<Vertex>& outVertices, std::vector<uint32_t>& outIndices,
                  std::vector<uint32_t>* outSource = nullptr);

} // namespace MeshTangents