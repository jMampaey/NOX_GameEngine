#pragma once

#include "imported_scene.hpp"
#include "nox_anim.hpp"
#include "nox_skel.hpp"

#include <string>
#include <vector>

// ── Skeletons and clips: import -> cooked data (Skeletal animation, step 1) ─
//
// Pure functions from an ImportedScene to what .noxskel / .noxanim hold, and
// the writers for both. No .meta, no AssetType: model_cook wires these into
// the model's sub-assets.
//
// What the cook bakes (so the runtime never sees it):
//   - The skin's rootTransform (the non-joint nodes above the roots) and the
//     model's import scale, into the root joints' rest pose and into every
//     clip frame's root poses. Model space is then exactly the space of the
//     cooked .noxmesh vertices, which are scaled by the same import scale.
//   - The inverse bind matrices are rescaled to match (S^-1 * IBM), so the
//     rest pose still skins to the identity.
//   - Clips are resampled (D3) into evenly spaced frames, ~30 per second:
//     STEP holds, LINEAR lerps (slerp for rotations), CUBICSPLINE is
//     evaluated as glTF's Hermite spline.
//
// Cooker-internal (std::vector / std::string), never in a shared header.

struct SkeletonData {
    std::vector<NoxJoint> joints; // parents first (IsValidJointTable)
};

struct ClipData {
    uint32_t                  jointCount = 0;
    uint32_t                  frameCount = 0;
    float                     duration   = 0.f; // seconds; frame f is at f * duration / (frameCount - 1)
    std::vector<NoxJointPose> poses;            // frameCount * jointCount, frame-major
    float                     boundsMin[3] = {0.f, 0.f, 0.f};
    float                     boundsMax[3] = {0.f, 0.f, 0.f};
};

// The skin's joints as a .noxskel table, with rootTransform and `scale`
// baked in. False (with `error`) for no joints, more than
// NOX_SKEL_MAX_JOINTS, a scale that isn't finite and positive, or a joint
// table that isn't parents first.
bool BuildSkeleton(const ImportedSkin& skin, float scale, SkeletonData* out, std::string* error = nullptr);

// `animation` resampled for `skin` (its joints, in the skin's order), with
// rootTransform and `scale` baked into the root poses. Channels on nodes
// that aren't joints of the skin are ignored. The clip starts at
// animation.start. False (with `error`) for a bad scale, a skin without
// joints, or a clip longer than NOX_ANIM_MAX_FRAMES. Bounds are left zero:
// ComputeClipBounds fills them.
bool ResampleClip(const ImportedAnimation& animation, const ImportedSkin& skin, float scale, ClipData* out,
                  std::string* error = nullptr);

// The skin a clip animates: the one with the most joints targeted by its
// channels (the lowest index on a tie), or -1 when it targets none.
int32_t ClipSkin(const ImportedScene& scene, const ImportedAnimation& animation);

// Model-space matrix of every joint for one frame's local poses (row
// vectors: model[i] = local[i] * model[parent]). `model` must hold
// skeleton.joints.size() entries.
void ComputeModelPose(const SkeletonData& skeleton, const NoxJointPose* pose, mat4* model);

// Fills clip->boundsMin / boundsMax: every vertex of `meshes` (skinned by
// this skeleton, positions times `scale`), skinned in every frame. With no
// vertices the bounds are zero.
void ComputeClipBounds(const SkeletonData& skeleton, const std::vector<const ImportedMesh*>& meshes, float scale,
                       ClipData* clip);

// The rest pose of every joint, as one clip frame
std::vector<NoxJointPose> RestPose(const SkeletonData& skeleton);

// Writers. False for a null path, data that isn't valid for the format, or
// an I/O error. Notifies must be sorted by time and within [0, duration].
bool WriteNoxSkel(const char* dst, AssetID id, const SkeletonData& skeleton);
bool WriteNoxAnim(const char* dst, AssetID id, AssetID skeleton, const ClipData& clip,
                  const std::vector<NoxAnimNotify>& notifies = {});