#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// The .noxmesh cooked mesh format.
///
/// **File layout** (no padding between sections):
/// | Section         | Size                                   |
/// |-----------------|----------------------------------------|
/// | NoxMeshHeader   | 32 bytes, always at byte 0             |
/// | Vertex[]        | `vertexCount * sizeof(Vertex)` bytes   |
/// | uint32_t[]      | `indexCount * sizeof(uint32_t)` bytes  |
///
/// Loading is two freads after the header: no parsing, no dynamic offsets.
/// The cooker (engine.cooker.exe) is the only tool that writes this format;
/// the runtime engine never reads source assets directly.
///
/// The header carries the asset's AssetID. MeshLoader compares it with the ID
/// it was asked for, so a stray or mis-copied cooked file is rejected instead
/// of silently loaded as the wrong asset.
///
/// **Versioning:** bump NOX_MESH_VERSION on any incompatible layout change and
/// re-run the cooker. MeshLoader rejects files with a mismatched version.

/// Magic number at the start of every .noxmesh file ('MNOX' in little-endian).
constexpr uint32_t NOX_MESH_MAGIC = 0x584F4E4D;

/// Current .noxmesh version. v2: Vertex gained uv[2]. v3: header gained AssetID.
constexpr uint32_t NOX_MESH_VERSION = 3;

/// Header at the start of every .noxmesh file.
struct NoxMeshHeader {
    uint32_t magic;       ///< Must equal NOX_MESH_MAGIC.
    uint32_t version;     ///< Must equal NOX_MESH_VERSION.
    uint32_t vertexCount; ///< Number of Vertex elements that follow.
    uint32_t indexCount;  ///< Number of uint32_t indices that follow the vertices.
    AssetID  id;          ///< The asset this file was cooked from (INVALID_ASSET only in transitional cooks).
};
static_assert(sizeof(NoxMeshHeader) == 32, "NoxMeshHeader must be 32 bytes");