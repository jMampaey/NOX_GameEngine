#pragma once

#include "nox_scene.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "component_registry.hpp"

#include <cstddef>
#include <string>
#include <vector>

// ── SceneSerializer ────────────────────────────────────────────────────────
//
// Saves the scene (entities, hierarchy, transforms, mesh / material /
// rigidbody components, and the materials they use) to .noxscene JSON, and
// loads it back. Phase 14, Decisions 1–6:
//   - Runtime handles are never written: meshes and textures are stored as
//     AssetID strings, materials as an index into the file's own table,
//     parents as an index into the entity array.
//   - Parents are written before their children, and a parent index must be
//     smaller than the entity's own index — which also makes cycles impossible.
//   - Loading is transactional: the whole file is parsed and validated first,
//     and the live scene is only touched if that succeeds. A broken file never
//     leaves half a scene behind.
//   - No GPU work: loading doesn't load any asset (see SceneAssets), so this
//     runs and is tested without a renderer.
//
// Implemented in engine/core/src/systems/scene_serializer.cpp, part of
// engine.systems.objects (editor + tests only). nlohmann-json is used only in
// that file and never appears in a header.
//
// All functions are main-thread only and never throw.

namespace SceneSerializer {

    // ── Hot-reload snapshot (Phase 17, Step 6) ──────────────────────────────
    // A game.dll rebuild can change a component's struct. Before the old DLL
    // is unloaded, SnapshotComponents writes every game component on every
    // entity to JSON *by field name* and removes those types from the scene;
    // after the new DLL registered its components, RestoreComponents reads
    // them back into the new layout. Fields that still exist keep their
    // values, new fields get their defaults, removed fields are skipped (and
    // counted). A component the new build doesn't register — or whose stored
    // values its Validate now rejects — is kept as an unresolved component,
    // so nothing is lost.
    //
    // Material fields are snapshotted as live MaterialHandles (the material
    // registry doesn't change across a reload), every field is written
    // regardless of VisibleIf.

    struct ComponentSnapshot {
        struct Entry {
            EntityID    entity = INVALID_ENTITY;
            std::string name;
            std::string json;
        };
        std::vector<Entry> entries;
    };

    struct RestoreResult {
        uint32_t restored      = 0; // back as real components
        uint32_t unresolved    = 0; // kept as JSON: not registered, or no longer valid
        uint32_t skippedFields = 0; // stored fields the new type no longer has
    };

    // Snapshots every component owned by `owner` (ComponentOwner::Game for
    // game.dll) on every entity into `out`, replacing its contents, then
    // removes those component types from the scene. Returns the entry count.
    uint32_t SnapshotComponents(IScene* scene, ComponentOwner owner, ComponentSnapshot* out);

    // Restores a snapshot into the scene through the scene's current registry.
    // Entities that no longer exist are skipped.
    RestoreResult RestoreComponents(IScene* scene, const ComponentSnapshot& snapshot);

    // Serialize the whole scene. Materials that no entity uses are not saved;
    // the file's material indices are assigned in first-use order.
    SceneResult SaveToString(std::string& out, IScene* scene, const MaterialRegistry* materials);

    // Replace the whole scene: on success the scene is cleared, the material
    // registry is emptied (MaterialRegistry::Shutdown), and both are rebuilt
    // from the file. On failure nothing is touched.
    SceneResult LoadFromString(const char* text, size_t length, IScene* scene, MaterialRegistry* materials);

    // File wrappers. SaveToFile writes atomically (WriteFileAtomic), so a crash
    // mid-save never destroys the previous file.
    SceneResult SaveToFile(const char* path, IScene* scene, const MaterialRegistry* materials);
    SceneResult LoadFromFile(const char* path, IScene* scene, MaterialRegistry* materials);

    // Serialize one entity and its descendants (the root is written as a root).
    // Used by Duplicate in the editor.
    SceneResult SaveSubtreeToString(std::string& out, EntityID root, IScene* scene, const MaterialRegistry* materials);

    // Add the file's entities to the scene WITHOUT clearing it. Root entities of
    // the file become children of `parent` (or roots for INVALID_ENTITY), placed
    // after the existing siblings. A file material identical to an existing one
    // (same name, texture and tint) reuses that material instead of creating a
    // copy, so duplicating an entity doesn't duplicate its material.
    // outFirstRoot (optional) receives the first created root entity.
    // Transactional like LoadFromString: on failure nothing is added.
    SceneResult LoadAdditiveFromString(const char* text, size_t length, IScene* scene, MaterialRegistry* materials,
                                       EntityID parent = INVALID_ENTITY, EntityID* outFirstRoot = nullptr);

    // Turns unresolved components (kept as raw JSON because their type wasn't
    // registered when the scene was loaded) into real components, for every
    // type the scene's ComponentRegistry knows now. Call it whenever
    // components get registered: after game.dll loads and after every hot
    // reload. A component whose JSON doesn't validate against the current
    // type stays unresolved, with a warning. Returns how many were resolved.
    uint32_t ResolveUnresolvedComponents(IScene* scene);

} // namespace SceneSerializer