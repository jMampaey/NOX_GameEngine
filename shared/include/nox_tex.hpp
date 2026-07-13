#pragma once
#include <cstdint>

// ── .noxtex binary format ──────────────────────────────────────────────────
//
// File layout (no padding between sections):
//
//   [ NoxTexHeader ]   16 bytes, always at byte 0
//   [ uint8_t[] ]      width * height * 4 bytes of RGBA8 pixel data
//
// Loading is one fread after the header — no parsing, no dynamic offsets.
// The cooker (engine.cooker.exe) is the only tool that writes this format;
// the runtime engine never reads source image files directly.
//
// Versioning: bump NOX_TEX_VERSION on any incompatible layout change and
// re-run the cooker. TextureLoader rejects files with a mismatched version.

constexpr uint32_t NOX_TEX_MAGIC   = 0x5845544E; // 'NTEX' in little-endian
constexpr uint32_t NOX_TEX_VERSION = 1;

struct NoxTexHeader {
    uint32_t magic;   // must equal NOX_TEX_MAGIC
    uint32_t version; // must equal NOX_TEX_VERSION
    uint32_t width;   // texture width in pixels
    uint32_t height;  // texture height in pixels
    // pixel data follows immediately — width * height * 4 bytes (RGBA8)
};
static_assert(sizeof(NoxTexHeader) == 16, "NoxTexHeader must be 16 bytes");