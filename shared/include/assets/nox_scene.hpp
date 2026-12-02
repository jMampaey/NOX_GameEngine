#pragma once

#include <cstdint>

/// @file
/// .noxscene format versions and SceneResult.
///
/// A scene file is JSON, written and read by SceneSerializer.
///
/// **Versioning:** bump NOX_SCENE_VERSION on any incompatible change. Adding an
/// optional key is compatible: unknown keys are ignored by older readers.
///
/// | Version | Change |
/// |---------|--------|
/// | 1 | Fixed keys per entity (transform, mesh, material, rigidbody, camera, debugShowcase), plus optional "components". |
/// | 2 | Every component in "components", keyed by its registered name ("nox.Transform", "game.Health", ...), fields by name. |
/// | 3 | No top-level "materials" table: material fields (nox.Material.material) are asset UUIDs like meshes. v1/v2 files still load; their table comes back as SceneSerializer::LegacyMaterials for the editor's migration. |
/// | 4 | Every entity has a required "uuid" (EntityUUID, unique within the file). v1-v3 files load with generated UUIDs. |
///
/// Saving always writes NOX_SCENE_VERSION. Loading accepts every version from
/// NOX_SCENE_MIN_VERSION up; older files are upgraded by opening and saving.

/// The .noxscene version that is written.
constexpr uint32_t NOX_SCENE_VERSION     = 4;
/// The oldest .noxscene version that still loads.
constexpr uint32_t NOX_SCENE_MIN_VERSION = 1;

/// Result of a scene operation.
///
/// POD: safe to pass around and to log. No exceptions, no allocation.
struct SceneResult {
    bool ok = false; ///< True on success.
    /// On failure, what was wrong and where, e.g. "entities[3].parent: 7 is not < 3".
    char message[256] = {};
};