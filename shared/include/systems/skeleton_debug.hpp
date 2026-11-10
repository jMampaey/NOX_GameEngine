#pragma once

#include "animation_assets.hpp"
#include "animation_playback.hpp"
#include "i_debug_draw.hpp"
#include "i_scene.hpp"

#include <vector>

/// @file
/// The skeleton overlay: every animated entity's current pose as debug lines (Skeletal animation).

/// Draws the poses in AnimationPoses as bones: one line from each joint to its
/// parent, and a small marker on every joint.
///
/// Positions are the pose's model-space joint matrices taken into world space
/// with the entity's world transform, so the overlay sits where the skinned
/// mesh will once it deforms (GPU skinning, step 4).
///
/// Part of engine.systems.objects. Main thread only.
namespace SkeletonDebug {

    /// A bone: a joint and its parent, in world space.
    struct Bone {
        vec3 from; ///< The parent joint.
        vec3 to;   ///< The joint.
    };

    /// Bone colour (orange), visible against the grid and the physics overlay.
    inline const vec3 kBoneColor  = {1.f, 0.6f, 0.1f};
    /// Joint marker colour.
    inline const vec3 kJointColor = {1.f, 0.9f, 0.4f};
    /// Joint marker half-size in metres.
    constexpr float kJointSize = 0.025f;

    /// Collects the world-space bones and joints of every pose.
    ///
    /// Poses whose skeleton isn't loaded, or whose joint count doesn't match
    /// it, are skipped.
    /// @param scene     For the entities' world transforms.
    /// @param poses     The poses (AnimationSystem::Poses()).
    /// @param skeletons For each pose's joint parents.
    /// @param[out] bones  Receives one Bone per joint that has a parent, plus a stub for every
    ///                    leaf joint (its offset from its parent, turned by its own rotation);
    ///                    cleared first. May be null.
    /// @param[out] joints Receives every joint's position; cleared first. May be null.
    /// @return The number of poses drawn.
    uint32_t Collect(IScene* scene, const AnimationPoses& poses, const SkeletonRegistry* skeletons,
                     std::vector<Bone>* bones, std::vector<vec3>* joints);

    /// Queues the bones and joints of every pose on @p debugDraw for this frame.
    ///
    /// Drawn on top of geometry. Like every custom shape, visible only while
    /// debug drawing and its Custom Shapes category are on.
    /// @param scene     For the entities' world transforms.
    /// @param poses     The poses (AnimationSystem::Poses()).
    /// @param skeletons For each pose's joint parents.
    /// @param debugDraw Where to queue the lines; nothing happens when null.
    void Draw(IScene* scene, const AnimationPoses& poses, const SkeletonRegistry* skeletons, IDebugDraw* debugDraw);

} // namespace SkeletonDebug