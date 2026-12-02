#pragma once

#include "animation_assets.hpp"
#include "animation_playback.hpp"
#include "animator_component.hpp"
#include "event_bus.hpp"
#include "i_scene.hpp"
#include "mesh_registry.hpp"

#include <vector>

/// @file
/// The animation update: nox.Animator components to poses (Skeletal animation, step 3).

/// Runs every nox.Animator: advances its clip, crossfades, builds the pose
/// and publishes the notifies passed.
///
/// PlaySession calls Update() once per frame after the game update (D6), so
/// a clip the game picks this frame is used this frame. Nothing runs in Edit
/// mode.
///
/// For each entity with a nox.Animator:
/// - The skeleton is the one of the entity's own nox.Mesh
///   (MeshRegistry::GetSkeleton). No mesh, a static mesh or a mesh that isn't
///   loaded yet: no pose.
/// - Skeleton and clips are requested from their registries the first time
///   they are needed and used once EngineHost::FlushAssets loaded them.
/// - A clip made for another skeleton (AnimationPose::Fits) is ignored: the
///   entity shows the rest pose.
/// - The playback state lives in the component's Transient fields, so
///   game.dll hot reload keeps it.
///
/// After the poses, every nox.JointAttachment on a child of an animated
/// entity gets its local transform from the joint it names (D8), in Update()
/// and Preview() alike.
///
/// Poses live in Poses() (D4) until the entity loses its nox.Animator or
/// skinned mesh, or Clear() is called.
///
/// Part of engine.systems.objects. Main thread only.
class AnimationSystem {
public:
    /// Sets the registries and the bus. Any may be null; without skeletons
    /// or clips nothing is animated.
    /// @param meshes    Meshes, for each entity's skeleton.
    /// @param skeletons Skeletons by AssetID.
    /// @param clips     Clips by AssetID.
    /// @param events    Bus for EVENT_ANIMATION_NOTIFY, or null.
    void Init(const MeshRegistry* meshes, SkeletonRegistry* skeletons, AnimationClipRegistry* clips,
              EventBus* events);

    /// Advances every nox.Animator in @p scene by @p deltaTime and rebuilds its pose.
    /// @param scene     The scene being played.
    /// @param deltaTime Seconds; the component's speed is applied on top.
    void Update(IScene* scene, float deltaTime);

    /// Builds every nox.Animator's pose for Edit mode (D6): its #AnimatorDesc::clip
    /// at time 0, or the rest pose without one.
    ///
    /// Nothing advances, no notify fires and the component isn't written, so
    /// the scene stays exactly as authored. The editor calls it every frame
    /// while no PlaySession is active, so the skeleton overlay follows the
    /// clip picked in the Inspector.
    /// @param scene The scene being edited.
    void Preview(IScene* scene);

    /// Drops every pose and forgets which assets were requested. PlaySession
    /// calls it on Begin and End.
    void Clear();

    /// @return The current poses, by entity.
    [[nodiscard]] const AnimationPoses& Poses() const { return m_poses; }

private:
    void Run(IScene* scene, float deltaTime, bool preview);
    void ApplyAttachments(IScene* scene);
    bool UpdateEntity(IScene* scene, EntityID entity, AnimatorComponent& animator, float deltaTime, bool preview);
    const SkeletonAsset*      Skeleton(const AssetID& id);
    const AnimationClipAsset* Clip(const AssetID& id);
    bool                      FirstRequest(const AssetID& id);

    const MeshRegistry*    m_meshes    = nullptr;
    SkeletonRegistry*      m_skeletons = nullptr;
    AnimationClipRegistry* m_clips     = nullptr;
    EventBus*              m_events    = nullptr;

    AnimationPoses m_poses;

    // Reused between frames: no allocation once the scene has stopped growing
    std::vector<EntityID>     m_entities;
    std::vector<EntityID>     m_animated;
    std::vector<EntityID>     m_stale;
    std::vector<AssetID>      m_requested; // asked for once; a failed load isn't retried every frame
    std::vector<FiredNotify>  m_fired;
    std::vector<NoxJointPose> m_scratch;
};