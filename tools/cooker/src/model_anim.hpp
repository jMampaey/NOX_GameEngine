#pragma once

#include "imported_scene.hpp"
#include "model_meta.hpp"
#include "nox_anim.hpp"

#include <string>
#include <vector>

// ── A model's skeletons and clips as sub-assets (Skeletal animation, D1) ───
//
// What model_import and model_cook do for animation, kept apart from the
// mesh / material code:
//
//   - Skeleton sub-assets: one per glTF skin with joints ("skeleton:<name>",
//     or "skeleton#<index>"), cooked to .noxskel (BuildSkeleton).
//   - AnimationClip sub-assets: one per glTF animation that animates a
//     skeleton's joints ("anim:<name>" / "anim#<index>"), cooked to .noxanim
//     for that skeleton (ResampleClip + ComputeClipBounds), naming the
//     skeleton sub-asset's UUID in its header. An animation that touches no
//     skin's joints (a door, a camera) isn't imported, with a warning.
//   - Both are imported whether or not importMaterials is set, and keep their
//     UUIDs across re-imports by key, like every sub-asset.
//   - A skin with more than NOX_SKEL_MAX_JOINTS joints is skipped (and its
//     clips with it), with a warning; its meshes stay static.
//
// The import scale (ModelImportSettings::scale) is baked into skeletons and
// clips exactly as into the meshes, so a skinned mesh and its skeleton agree.
//
// Notifies (D7, step 5) come from the model .meta's "clips" (ClipSettings,
// by the clip's key) and are written into the .noxanim sorted by time, each
// time clamped to the clip's duration.

// One key per imported skeleton, in skin order (skins that are skipped have none)
std::vector<std::string> ModelSkeletonKeys(const ImportedScene& scene, std::vector<std::string>* warnings = nullptr);

// One key per imported clip, in animation order
std::vector<std::string> ModelClipKeys(const ImportedScene& scene, std::vector<std::string>* warnings = nullptr);

// The Skeleton and AnimationClip entries after an import, for ImportModel:
// `existing` keeps the UUIDs of known keys (SyncSubAssets)
std::vector<SubAssetEntry> ImportModelAnimation(const ImportedScene& scene, const std::vector<SubAssetEntry>& existing,
                                                std::vector<std::string>* warnings);

// The .noxanim notifies of `clip`: `settings`' notifies (may be null: none)
// sorted by time (stable), times clamped to [0, duration], names hashed with
// NoxNotifyHash. A notify the .meta shouldn't have held (IsValidClipNotify)
// is skipped, with a warning.
std::vector<NoxAnimNotify> BuildClipNotifies(const ClipSettings* settings, float duration,
                                             std::vector<std::string>* warnings = nullptr);

// Cook one Skeleton / AnimationClip sub-asset from a parsed model to `dst`.
// False (logged) when the key is no longer in the file, the data can't be
// cooked, or (a clip) its skeleton isn't a sub-asset of the model.
bool CookModelSkeleton(const ImportedScene& scene, const ModelMetaData& data, const SubAssetEntry& entry,
                       const char* label, const char* dst);
bool CookModelClip(const ImportedScene& scene, const ModelMetaData& data, const SubAssetEntry& entry,
                   const char* label, const char* dst);