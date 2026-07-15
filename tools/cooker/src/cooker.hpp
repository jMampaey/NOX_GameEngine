#pragma once

#include <cstdint>

// ── Shared cook functions ──────────────────────────────────────────────────
//
// Used by both engine.cooker.exe (CLI) and AssetWatcher (in-editor).
// This is the single implementation of the OBJ → .noxmesh and
// image → .noxtex pipelines — no duplication between the two sites.
//
// Both functions:
//   - Return true on success, false on any failure (errors go to stderr)
//   - Are safe to call from any thread (no shared state)
//   - Do not allocate on the heap beyond what stb_image requires internally

// Cook a single .obj file to a .noxmesh binary.
// src  — path to the source .obj file
// dst  — path to write the .noxmesh file (must be writable)
bool CookMesh(const char* src, const char* dst);

// Cook a single image file (.png / .jpg / .jpeg / .tga) to a .noxtex binary.
// src  — path to the source image file
// dst  — path to write the .noxtex file (must be writable)
bool CookTexture(const char* src, const char* dst);