#pragma once
#include <cstdint>

#include "asset_id.hpp"

// ── .noxmesh binary format ─────────────────────────────────────────────────
//
// File layout (no padding between sections):
//
//   [ NoxMeshHeader ]   32 bytes, always at byte 0
//   [ Vertex[] ]        vertexCount × sizeof(Vertex) bytes
//   [ uint32_t[] ]      indexCount  × sizeof(uint32_t) bytes
//
// Loading is two fread called after the header - no parsing, no dynamic
// offsets. The cooker (engine.cooker.exe) is the only tool that writes
// this format; the runtime engine never reads source assets directly
//
// The header carries the asset's AssetID (Phase 13). MeshLoader compares it
// with the ID it was asked for, so a stray or mis-copied cooked file is
// rejected instead of silently loaded as the wrong asset.
//
// Versioning: bump NOX_MESH_VERSION on any incompatible layout change and
// re-run the cooker. MeshLoader rejects files with a mismatched version

constexpr uint32_t NOX_MESH_MAGIC = 0x584F4E4D; // 'MNOX' in little-endian
constexpr uint32_t NOX_MESH_VERSION = 3; // v2: Vertex gained uv[2]; v3: header gained AssetID

struct NoxMeshHeader {
    uint32_t magic; // must be equal to NOX_MESH_MAGIC
    uint32_t version; // must be equal to NOX_MESH_VERSION
    uint32_t vertexCount; // number of Vertex elements that follow
    uint32_t indexCount; // number of uint32_t index elements that follow
    AssetID  id; // the asset this file was cooked from (INVALID_ASSET only in transitional cooks)
};
static_assert(sizeof(NoxMeshHeader) == 32, "NoxMeshHeader must be 32 bytes");