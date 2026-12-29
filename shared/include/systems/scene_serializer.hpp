#pragma once

#include "nox_scene.hpp"
#include "i_scene.hpp"
#include "component_registry.hpp"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

/// @file
/// SceneSerializer: .noxscene save and load, copy/paste of subtrees, and the hot-reload snapshot.

/// Saves the scene (entities, hierarchy and every component) to .noxscene JSON, and loads it back.
///
/// - **Runtime handles are never written.** Meshes, textures and materials
///   are stored as AssetID strings, parents as an index into the entity array.
/// - **Parents come first.** A parent is written before its children, and a
///   parent index must be smaller than the entity's own index, which also
///   makes cycles impossible.
/// - **Loading is transactional.** The whole file is parsed and validated
///   first, and the live scene is only touched if that succeeds, so a broken
///   file never leaves half a scene behind.
/// - **No GPU work.** Loading doesn't load any asset (see SceneAssets), so
///   this runs and is tested without a renderer.
///
/// Implemented in engine/core/src/systems/scene_serializer.cpp, part of
/// engine.systems.objects (editor, tests and game.exe). nlohmann-json is used
/// only in that file and never appears in a header.
///
/// All functions are main-thread only and never throw.
namespace SceneSerializer {

    /// @name Hot-reload snapshot
    /// A game.dll rebuild can change a component's struct. Before the old DLL
    /// is unloaded, SnapshotComponents() writes every game component on every
    /// entity to JSON *by field name* and removes those types from the scene.
    /// After the new DLL registered its components, RestoreComponents() reads
    /// them back into the new layout. Fields that still exist keep their
    /// values, new fields get their defaults, and removed fields are skipped
    /// (and counted). A component the new build doesn't register, or whose
    /// stored values its Validate now rejects, is kept as an unresolved
    /// component, so nothing is lost.
    ///
    /// Every field is written, regardless of VisibleIf.
    /// @{

    /// Components saved by SnapshotComponents().
    struct ComponentSnapshot {
        /// One component on one entity.
        struct Entry {
            EntityID    entity = INVALID_ENTITY; ///< The entity it was on.
            std::string name;                    ///< Registered component name.
            std::string json;                    ///< Field values, by field name.
        };
        std::vector<Entry> entries; ///< Every saved component.
    };

    /// Outcome of RestoreComponents().
    struct RestoreResult {
        uint32_t restored      = 0; ///< Back as real components.
        uint32_t unresolved    = 0; ///< Kept as JSON: not registered, or no longer valid.
        uint32_t skippedFields = 0; ///< Stored fields the new type no longer has.
    };

    /// Saves every component of one owner and removes those types from the scene.
    /// @param scene    Scene to snapshot.
    /// @param owner    Whose components to save (ComponentOwner::Game for game.dll).
    /// @param[out] out Receives the snapshot; its previous contents are replaced.
    /// @return Number of entries saved.
    uint32_t SnapshotComponents(IScene* scene, ComponentOwner owner, ComponentSnapshot* out);

    /// Restores a snapshot through the scene's current registry.
    ///
    /// Entities that no longer exist are skipped.
    /// @param scene    Scene to restore into.
    /// @param snapshot Snapshot from SnapshotComponents().
    /// @return Counts of restored, unresolved and skipped data.
    RestoreResult RestoreComponents(IScene* scene, const ComponentSnapshot& snapshot);

    /// @}

    /// The materials table of a pre-v3 scene file.
    ///
    /// Before v3 a scene file had its own "materials" table, and material
    /// fields held an index into it. Such a file still loads: those fields
    /// load as INVALID_ASSET (the entity draws white), and this says what the
    /// table held and where it was used, so the editor can turn the table into
    /// .noxmat assets and fill the fields in.
    struct LegacyMaterials {
        /// One entry of the old table.
        struct Material {
            std::string name;                    ///< Material name in the old table.
            AssetID     texture = INVALID_ASSET; ///< Its texture.
            uint32_t    tint    = 0xFFFFFFFF;    ///< Its packed RGBA tint.
        };

        /// An AssetID field (nox.Material.material, or a game component's
        /// material field) that held `materials[materialIndex]`.
        struct Reference {
            EntityID    entity = INVALID_ENTITY; ///< Entity holding the field.
            std::string component;               ///< Registered component name, e.g. "nox.Material".
            uint32_t    fieldOffset   = 0;       ///< Byte offset of the AssetID in the component.
            uint32_t    materialIndex = 0;       ///< Index into #materials.
        };

        std::vector<Material>  materials;  ///< The old table.
        std::vector<Reference> references; ///< Where it was used.

        /// @return True if the file had no materials table.
        [[nodiscard]] bool Empty() const { return materials.empty(); }
    };

    /// @name Whole scene
    /// @{

    /// Serializes the whole scene.
    /// @param[out] out Receives the JSON.
    /// @param scene    Scene to save.
    /// @return Success, or what went wrong.
    SceneResult SaveToString(std::string& out, IScene* scene);

    /// Replaces the whole scene with the contents of a file.
    ///
    /// On success the scene is cleared and rebuilt, every entity keeping its
    /// saved UUID (v4). On failure nothing is touched.
    /// @param text   The JSON.
    /// @param length Length of @p text in bytes.
    /// @param scene  Scene to load into.
    /// @param[out] legacy Optional; cleared, and receives a v1/v2 file's
    ///                    materials table. Without it, such a table is only
    ///                    logged as a warning.
    /// @return Success, or what was wrong and where.
    SceneResult LoadFromString(const char* text, size_t length, IScene* scene, LegacyMaterials* legacy = nullptr);

    /// SaveToString() into a file, written atomically (WriteFileAtomic).
    ///
    /// A crash mid-save never destroys the previous file.
    /// @param path  File to write.
    /// @param scene Scene to save.
    /// @return Success, or what went wrong.
    SceneResult SaveToFile(const char* path, IScene* scene);

    /// LoadFromString() from a file.
    /// @param path  File to read.
    /// @param scene Scene to load into.
    /// @param[out] legacy Optional; see LoadFromString().
    /// @return Success, or what was wrong and where.
    SceneResult LoadFromFile(const char* path, IScene* scene, LegacyMaterials* legacy = nullptr);

    /// @}

    /// @name Subtrees
    /// @{

    /// Serializes one entity and its descendants, with the root written as a root.
    ///
    /// Entity UUIDs are written too. Used by the editor's Duplicate, and by
    /// undo to keep a deleted subtree.
    /// @param[out] out Receives the JSON.
    /// @param root     Top entity of the subtree.
    /// @param scene    Scene it lives in.
    /// @return Success, or what went wrong.
    SceneResult SaveSubtreeToString(std::string& out, EntityID root, IScene* scene);

    /// What LoadAdditiveFromString() does with the file's entity UUIDs.
    enum class UUIDMode : uint32_t {
        /// Every added entity gets a new UUID: Duplicate and paste, since a copy is a new entity.
        /// References between the added entities follow along (RemapEntityReferences()).
        Regenerate,
        /// The saved UUIDs are kept: undo restoring deleted entities. Fails
        /// (nothing added) if any of them is already in use in the scene.
        /// Pre-v4 text has no UUIDs, so its entities get new ones either way.
        Keep,
    };

    /// Which entity became which: a UUID in the copied text, and the UUID of the entity made from it.
    using EntityUUIDMap = std::unordered_map<EntityUUID, EntityUUID, EntityUUIDHash>;

    /// Points copied entities at each other instead of at the originals.
    ///
    /// Looks at every entity reference (`EntityUUID` field) of every copy. If
    /// it points at an original that was copied too, it now points at that
    /// copy: a copied character attacks with its own sword. A reference to
    /// anything else is left alone. Works for unresolved components as well.
    ///
    /// LoadAdditiveFromString() does this by itself for the entities of one
    /// text. Call it when several texts were copied as one group, with the
    /// maps of all of them together.
    /// @param scene  Scene that holds the copies.
    /// @param copies Original UUID to copy UUID.
    /// @return Number of references changed.
    uint32_t RemapEntityReferences(IScene* scene, const EntityUUIDMap& copies);

    /// Adds a file's entities to the scene without clearing it.
    ///
    /// The file's root entities become children of @p parent, placed after
    /// the existing siblings. Material fields are asset IDs, so a copy shares
    /// its materials with the original. Transactional like LoadFromString():
    /// on failure nothing is added. An old file's materials table is ignored
    /// with a warning.
    /// @param text   The JSON.
    /// @param length Length of @p text in bytes.
    /// @param scene  Scene to add to.
    /// @param parent Parent for the file's roots, or INVALID_ENTITY to add them as roots.
    /// @param[out] outFirstRoot Optional; receives the first created root entity.
    /// @param uuids  What to do with the saved UUIDs.
    /// @param[out] outCopies Optional; with UUIDMode::Regenerate, every entity's saved and new
    ///                       UUID are added to it. What it already holds stays.
    /// @return Success, or what was wrong and where.
    SceneResult LoadAdditiveFromString(const char* text, size_t length, IScene* scene,
                                       EntityID parent = INVALID_ENTITY, EntityID* outFirstRoot = nullptr,
                                       UUIDMode uuids = UUIDMode::Regenerate, EntityUUIDMap* outCopies = nullptr);

    /// @}

    /// Turns unresolved components into real ones, for every type the scene's registry knows now.
    ///
    /// Unresolved components are kept as raw JSON because their type wasn't
    /// registered when the scene was loaded. Call this whenever components get
    /// registered: after game.dll loads and after every hot reload. A component
    /// whose JSON doesn't validate against the current type stays unresolved,
    /// with a warning.
    /// @param scene Scene to update.
    /// @return Number of components resolved.
    uint32_t ResolveUnresolvedComponents(IScene* scene);

} // namespace SceneSerializer