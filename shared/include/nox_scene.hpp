#pragma once

#include <cstdint>

// ── .noxscene format constants ─────────────────────────────────────────────
//
// A scene file is JSON (Phase 14, Decision 3), written and read by
// SceneSerializer. The format is documented in engine_design.md, Phase 14.
//
// Versioning: bump NOX_SCENE_VERSION on any incompatible change. A file with a
// different version is rejected — the same rule as the cooked formats. Adding
// an OPTIONAL key is compatible: unknown keys are ignored by older readers.

constexpr uint32_t NOX_SCENE_VERSION = 1;

// Result of a scene operation. On failure, message says what was wrong and
// where, e.g. "entities[3].parent: 7 is not < 3". POD — safe to pass around
// and to log; no exceptions, no allocation.
struct SceneResult {
    bool ok = false;
    char message[256] = {};
};
