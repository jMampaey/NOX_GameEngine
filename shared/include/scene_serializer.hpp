#pragma once

#include "nox_scene.hpp"
#include "i_scene.hpp"
#include "component_registry.hpp"

#include <cstddef>
#include <string>
#include <vector>

// ── SceneSerializer ────────────────────────────────────────────────────────
//
// Saves the scene (entities, hierarchy and every component) to .noxscene JSON,
// and loads it back. Phase 14, Decisions 1–6:
//   - Runtime handles are never written: meshes, textures and (since v3,
//     Phase 19) materials are stored as AssetID strings, parents as an index
//     into the entity array.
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
    // Every field is written regardless of VisibleIf.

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

    // ── Old-style materials (Phase 19, Step 3) ──────────────────────────────
    // Before v3 a scene file had its own "materials" table and material
    // fields held an index into it. Such a file still loads: those fields
    // load as INVALID_ASSET (the entity draws white), and LegacyMaterials says
    // what the table held and where it was used, so the editor can turn the
    // table into .noxmat assets and fill the fields in (Step 4).
    struct LegacyMaterials {
        struct Material {
            std::string name;
            AssetID     texture = INVALID_ASSET;
            uint32_t    tint    = 0xFFFFFFFF;
        };
        // An AssetID field (nox.Material.material, or a game component's
        // material field) that held materials[materialIndex]
        struct Reference {
            EntityID    entity = INVALID_ENTITY;
            std::string component;         // registered name, e.g. "nox.Material"
            uint32_t    fieldOffset   = 0; // byte offset of the AssetID in the component
            uint32_t    materialIndex = 0; // into materials
        };
        std::vector<Material>  materials;
        std::vector<Reference> references;

        [[nodiscard]] bool Empty() const { return materials.empty(); }
    };

    // Serialize the whole scene
    SceneResult SaveToString(std::string& out, IScene* scene);

    // Replace the whole scene: on success the scene is cleared and rebuilt from
    // the file, every entity keeping its saved UUID (v4). On failure nothing is touched. legacy (optional) is cleared and
    // receives a v1 / v2 file's materials table; without it, such a table is
    // only logged as a warning.
    SceneResult LoadFromString(const char* text, size_t length, IScene* scene, LegacyMaterials* legacy = nullptr);

    // File wrappers. SaveToFile writes atomically (WriteFileAtomic), so a crash
    // mid-save never destroys the previous file.
    SceneResult SaveToFile(const char* path, IScene* scene);
    SceneResult LoadFromFile(const char* path, IScene* scene, LegacyMaterials* legacy = nullptr);

    // Serialize one entity and its descendants (the root is written as a root).
    // Entity UUIDs are written too. Used by Duplicate in the editor, and by
    // undo to keep a deleted subtree (Phase 20).
    SceneResult SaveSubtreeToString(std::string& out, EntityID root, IScene* scene);

    // What LoadAdditiveFromString does with the file's entity UUIDs (Phase 20)
    enum class UUIDMode : uint32_t {
        Regenerate, // every added entity gets a new UUID: Duplicate, paste — a copy is a new entity
        Keep,       // the saved UUIDs are kept: undo restoring deleted entities. Fails (nothing
                    // added) if any of them is already in use in the scene. Pre-v4 text has
                    // no UUIDs, so its entities get new ones either way.
    };

    // Add the file's entities to the scene WITHOUT clearing it. Root entities of
    // the file become children of `parent` (or roots for INVALID_ENTITY), placed
    // after the existing siblings. Material fields are asset IDs, so a copy
    // shares its materials with the original.
    // outFirstRoot (optional) receives the first created root entity.
    // Transactional like LoadFromString: on failure nothing is added. An old
    // file's materials table is ignored with a warning.
    SceneResult LoadAdditiveFromString(const char* text, size_t length, IScene* scene,
                                       EntityID parent = INVALID_ENTITY, EntityID* outFirstRoot = nullptr,
                                       UUIDMode uuids = UUIDMode::Regenerate);

    // Turns unresolved components (kept as raw JSON because their type wasn't
    // registered when the scene was loaded) into real components, for every
    // type the scene's ComponentRegistry knows now. Call it whenever
    // components get registered: after game.dll loads and after every hot
    // reload. A component whose JSON doesn't validate against the current
    // type stays unresolved, with a warning. Returns how many were resolved.
    uint32_t ResolveUnresolvedComponents(IScene* scene);

} // namespace SceneSerializer