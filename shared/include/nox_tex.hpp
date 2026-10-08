#pragma once
#include <cstdint>

#include "asset_id.hpp"

// ── .noxtex binary format ──────────────────────────────────────────────────
//
// File layout (no padding between sections):
//
//   [ NoxTexHeader ]   32 bytes, always at byte 0
//   [ uint8_t[] ]      width * height * 4 bytes of RGBA8 pixel data
//
// Loading is one fread after the header — no parsing, no dynamic offsets.
// The cooker (engine.cooker.exe) is the only tool that writes this format;
// the runtime engine never reads source image files directly.
//
// The header carries the asset's AssetID (Phase 13). TextureLoader compares it
// with the ID it was asked for, so a stray or mis-copied cooked file is
// rejected instead of silently loaded as the wrong asset.
//
// Versioning: bump NOX_TEX_VERSION on any incompatible layout change and
// re-run the cooker. TextureLoader rejects files with a mismatched version.

constexpr uint32_t NOX_TEX_MAGIC   = 0x5845544E; // 'NTEX' in little-endian
constexpr uint32_t NOX_TEX_VERSION = 2;          // v2: header gained AssetID

struct NoxTexHeader {
    uint32_t magic;   // must equal NOX_TEX_MAGIC
    uint32_t version; // must equal NOX_TEX_VERSION
    uint32_t width;   // texture width in pixels
    uint32_t height;  // texture height in pixels
    AssetID  id;      // the asset this file was cooked from (INVALID_ASSET only in transitional cooks)
    // pixel data follows immediately — width * height * 4 bytes (RGBA8)
};
static_assert(sizeof(NoxTexHeader) == 32, "NoxTexHeader must be 32 bytes");