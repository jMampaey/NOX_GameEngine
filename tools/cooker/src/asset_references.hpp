#pragma once

#include "cooker.hpp"

#include <cstddef>
#include <string>
#include <vector>

// ── Asset references (package only referenced assets) ─────────────────────
//
// Which source files a set of scenes actually needs, and which references
// point at nothing. Packaging uses it to cook only what the shipped scenes
// reach, and to refuse a package with a broken reference instead of shipping
// a scene that draws white walls.
//
// Starting from every UUID in the scenes, it follows:
//   scene   → any asset UUID in any field (nox.Mesh, nox.Material,
//             nox.Environment, nox.Animator, game components, ...)
//   .noxmat → its five texture slots
//   model   → itself, from any of its sub-assets (mesh, clip, skeleton,
//             embedded texture/material): the whole file is cooked
//   model   → the .noxmat assets in its "materialRemap"
//
// A scene string is treated as a reference when it parses as a valid UUID.
// Entity UUIDs (entities[].uuid) and references to them (a camera target, a
// parent) are entities, not assets, and are skipped. Every other UUID that is
// no asset is reported as missing, with where it was found.
//
// Pure apart from reading .noxmat files and model .meta files from disk.

struct SceneFile {
    std::string name; // shown in messages ("scenes/demos/demo_arena.noxscene")
    std::string text; // the .noxscene JSON
};

struct AssetReferenceResult {
    std::vector<size_t>      needed;   // indices into `sources`, ascending
    std::vector<std::string> neededBy; // per `needed` entry: the first thing that referenced it
    std::vector<std::string> missing;  // "<where>: <uuid> is not an asset"
};

// sources: CollectCookSources' output. displayRoot is stripped from the
// front of source paths in messages (pass the asset root; may be empty).
AssetReferenceResult CollectReferencedSources(const std::vector<CookSource>& sources,
                                              const std::vector<SceneFile>& scenes,
                                              const std::string&            displayRoot = {});