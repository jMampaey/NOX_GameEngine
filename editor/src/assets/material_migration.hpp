#pragma once

#include "cooker.hpp" // MaterialSource
#include "i_scene.hpp"
#include "scene_serializer.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// ── Material migration (Phase 19, Step 4) ──────────────────────────────────
//
// Turns a v1 / v2 scene's materials table (SceneSerializer::LegacyMaterials)
// into material ASSETS and fills the references in. Two halves:
//
//   PlanMaterialMigration — pure: decides, for every table entry, which
//     material asset it becomes. Entries with the same texture and tint are
//     one material (the name doesn't matter: a table often had duplicates);
//     an existing material asset with that texture and tint is reused instead
//     of creating a copy. New ones get a free path in `folder`, named after
//     the old material, and a UUID chosen now.
//
//   ApplyMaterialMigration — writes each reference's asset ID into the exact
//     field it came from (entity, component, byte offset).
//
// The caller (EditorUI) runs the plan's creates through
// AssetWatcher::RequestCreateMaterial — with the planned UUIDs, so the
// references are valid before the files even exist — and then the scene
// can be saved as v3.
//
// No ImGui, no disk access: everything it needs is passed in, so it is
// tested without an editor.

struct ExistingMaterial {
    AssetID        id;
    std::string    path; // relative to the source root
    MaterialSource data;
};

struct MaterialMigrationPlan {
    struct NewMaterial {
        std::string    path; // "materials/checker.noxmat"
        AssetID        id;
        MaterialSource data;
    };
    std::vector<NewMaterial> create;        // files to create, in table order
    std::vector<AssetID>     assetForEntry; // legacy table index → its material asset
    uint32_t                 reused = 0;    // table entries matched to an existing asset
};

// isTaken(relativePath): something already exists there (on disk or in the
// asset database) — compared however the caller likes; the plan also avoids
// its own new paths, case-insensitively. newId: UUID source (tests pass a
// deterministic one).
MaterialMigrationPlan PlanMaterialMigration(const SceneSerializer::LegacyMaterials& legacy,
                                            const std::vector<ExistingMaterial>& existing,
                                            const std::string& folder,
                                            const std::function<bool(const std::string&)>& isTaken,
                                            const std::function<AssetID()>& newId = &AssetID::Generate);

// Writes plan.assetForEntry[reference.materialIndex] into every reference's
// field. A reference is skipped (and logged) if its entity, component or
// field is gone or isn't an AssetID field of type Material. Returns how many
// fields were filled.
uint32_t ApplyMaterialMigration(IScene* scene, const SceneSerializer::LegacyMaterials& legacy,
                                const MaterialMigrationPlan& plan);

// A file stem for an old material name: characters Windows doesn't allow
// become '_', leading / trailing spaces and dots go, empty becomes "Material"
std::string MaterialFileStem(const std::string& name);