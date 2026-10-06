#pragma once

#include <cstdint>

// ── .noxscene format constants ─────────────────────────────────────────────
//
// A scene file is JSON (Phase 14, Decision 3), written and read by
// SceneSerializer. The format is documented in engine_design.md, Phase 14.
//
// Versioning: bump NOX_SCENE_VERSION on any incompatible change. Adding an
// OPTIONAL key is compatible: unknown keys are ignored by older readers.
//
//   1  Phase 14: fixed keys per entity (transform, mesh, material, rigidbody,
//      camera, debugShowcase), plus optional "components" from Phase 17.
//   2  Phase 17, Step 5c: every component in "components", keyed by its
//      registered name ("nox.Transform", "game.Health", …), fields by name.
//   3  Phase 19, Step 3: no top-level "materials" table — material fields
//      (nox.Material.material) are asset UUIDs like meshes. v1 / v2 files
//      still load; their table comes back as SceneSerializer::LegacyMaterials
//      for the editor's migration.
//   4  Phase 20, Step 1: every entity has a required "uuid" (EntityUUID,
//      unique within the file). v1–v3 files load with generated UUIDs.
//
// Saving always writes NOX_SCENE_VERSION. Loading accepts every version from
// NOX_SCENE_MIN_VERSION up; older files are upgraded by opening and saving.

constexpr uint32_t NOX_SCENE_VERSION     = 4;
constexpr uint32_t NOX_SCENE_MIN_VERSION = 1;

// Result of a scene operation. On failure, message says what was wrong and
// where, e.g. "entities[3].parent: 7 is not < 3". POD — safe to pass around
// and to log; no exceptions, no allocation.
struct SceneResult {
    bool ok = false;
    char message[256] = {};
};