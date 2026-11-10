#pragma once

#include "animation_assets.hpp"
#include "types.hpp"

#include <cstdint>

/// @file
/// Sampling clips and building poses (Skeletal animation, step 2).
///
/// The CPU half of animation, with no ECS, renderer or timing in it: from a
/// clip and a time to local joint poses, blending two of those, and from local
/// poses to the model-space and skinning matrices the renderer needs.
///
/// **Sampling** (D3): a clip's frames are evenly spaced over its duration, so
/// a time maps straight to two neighbouring frames and a blend factor — no
/// key search. Translation and scale are lerped; rotations are nlerped along
/// the shorter arc (a frame apart, the difference from slerp is invisible).
///
/// **Time:** a looping clip wraps (negative times included: -0.25 s on a
/// 1 s clip is 0.75 s); a clip that doesn't loop holds its first and last
/// frame outside [0, duration]. A single-frame clip is a still pose.
///
/// **Matrices** follow the engine's row-vector convention (`p' = p * M`):
/// - model[i] = local[i] * model[parent]     (roots: local[i])
/// - skinning[i] = inverseBind[i] * model[i] (identity in the rest pose)
///
/// Every function writes to caller-owned arrays of the skeleton's (or clip's)
/// joint count, so a pose update allocates nothing.
namespace AnimationPose {

    /// The time inside the clip that @p time stands for: wrapped for a
    /// looping clip, clamped to [0, duration] otherwise.
    /// @param clip Clip.
    /// @param time Seconds; any finite value. Not finite gives 0.
    /// @param loop Whether the clip loops.
    /// @return Seconds in [0, duration] (a looping clip: [0, duration)).
    float ClipTime(const AnimationClipAsset& clip, float time, bool loop);

    /// Samples a clip's local joint poses at a time.
    /// @param clip     Clip with at least one frame.
    /// @param time     Seconds; wrapped or clamped as ClipTime() does.
    /// @param loop     Whether the clip loops.
    /// @param[out] out Receives clip.jointCount poses.
    void Sample(const AnimationClipAsset& clip, float time, bool loop, NoxJointPose* out);

    /// Blends two poses joint by joint: lerp for translation and scale,
    /// shortest-path nlerp for rotation.
    /// @param a       First pose (weight 1 - @p weight).
    /// @param b       Second pose (weight @p weight).
    /// @param count   Number of joints.
    /// @param weight  0 gives @p a, 1 gives @p b; clamped to [0, 1].
    /// @param[out] out Receives @p count poses; may be @p a or @p b.
    void Blend(const NoxJointPose* a, const NoxJointPose* b, uint32_t count, float weight, NoxJointPose* out);

    /// The skeleton's rest pose as local joint poses.
    /// @param skeleton Skeleton.
    /// @param[out] out Receives skeleton.joints.size() poses.
    void RestPose(const SkeletonAsset& skeleton, NoxJointPose* out);

    /// Local poses to model-space matrices (parents first, as the skeleton stores them).
    /// @param skeleton   Skeleton the poses are for.
    /// @param local      skeleton.joints.size() local poses.
    /// @param[out] model Receives skeleton.joints.size() matrices.
    void LocalToModel(const SkeletonAsset& skeleton, const NoxJointPose* local, mat4* model);

    /// Model-space matrices to skinning matrices: `inverseBind * model`.
    /// @param skeleton      Skeleton.
    /// @param model         skeleton.joints.size() model-space matrices.
    /// @param[out] skinning Receives skeleton.joints.size() matrices; may be @p model.
    void ModelToSkinning(const SkeletonAsset& skeleton, const mat4* model, mat4* skinning);

    /// Whether a clip can drive a skeleton: same joint count and, when the
    /// clip names one, the same skeleton asset.
    /// @param clip     Clip.
    /// @param skeleton Skeleton.
    /// @return True if Sample()'s output can go to LocalToModel() for this skeleton.
    bool Fits(const AnimationClipAsset& clip, const SkeletonAsset& skeleton);

} // namespace AnimationPose