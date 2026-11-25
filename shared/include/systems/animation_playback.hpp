#pragma once

#include "animation_assets.hpp"
#include "types.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

/// @file
/// Playing clips: time, crossfades and notifies (Skeletal animation, step 2),
/// and the per-entity store of the poses that come out (D4).
///
/// Still free of the ECS and the renderer: step 3 keeps one
/// AnimationPlayback::State per animated entity (its nox.Animator), calls
/// Play() when the component's clip changes, Advance() once per frame and
/// BuildPose() into the AnimationPoses store, which RenderSystem and the
/// joint sockets read.

/// One joint pose for one entity: what RenderSystem and sockets read.
struct EntityPose {
    AssetID                   skeleton;                     ///< The skeleton the matrices are for.
    std::vector<NoxJointPose> local;                        ///< Local joint poses (the blended sample).
    std::vector<mat4>         model;                        ///< Model-space joint matrices (sockets, the skeleton overlay).
    std::vector<mat4>         skinning;                     ///< `inverseBind * model` (the vertex shader).
    float                     boundsMin[3] = {0.f, 0.f, 0.f}; ///< The playing clips' bounds (D11), model space.
    float                     boundsMax[3] = {0.f, 0.f, 0.f}; ///< See #boundsMin.
    bool                      hasBounds    = false;         ///< False: no clip is playing; use the bind bounds alone.
};

/// The host-owned store of every animated entity's pose (D4): entity to matrices.
///
/// Not reflected and not saved — rebuilt every frame from the entities'
/// animation state. Main thread only.
class AnimationPoses {
public:
    /// The entity's pose, created (or resized) for @p skeleton's joint count.
    /// @param entity   The entity.
    /// @param skeleton The skeleton it is posed with.
    /// @return The entry, its arrays sized to the skeleton; the contents are the caller's to fill.
    EntityPose& Acquire(EntityID entity, const SkeletonAsset& skeleton);

    /// @param entity The entity. @return Its pose, or nullptr when it has none.
    [[nodiscard]] const EntityPose* Find(EntityID entity) const;

    /// Forgets an entity's pose (it stopped animating or was destroyed).
    /// @param entity The entity.
    void Remove(EntityID entity) { m_poses.erase(entity); }

    /// Forgets every pose (Stop, scene change).
    void Clear() { m_poses.clear(); }

    /// @return Number of entities with a pose.
    [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_poses.size()); }

    /// Visits every pose.
    /// @tparam Fn Callable as `fn(EntityID, const EntityPose&)`.
    /// @param fn  Called once per entity.
    template <typename Fn>
    void ForEach(Fn&& fn) const {
        for (const auto& [entity, pose] : m_poses) fn(entity, pose);
    }

private:
    std::unordered_map<EntityID, EntityPose> m_poses;
};

/// A notify passed during Advance() (D7): delivered as EVENT_ANIMATION_NOTIFY in step 3.
struct FiredNotify {
    AssetID  clip;     ///< The clip it belongs to.
    uint32_t nameHash; ///< NoxNotifyHash of its name: what game code compares.
    float    time;     ///< Its time in the clip, seconds.
};

/// Playback of one entity's clips.
///
/// **Time** advances by `dt * speed`. A negative or non-finite speed is
/// treated as 0 (playing backwards isn't supported: notifies would fire in
/// the wrong order). A looping clip wraps; one that doesn't stops on its last
/// frame and stays there.
///
/// **Crossfade** (D5): Play() with a new clip and a crossfade time keeps the
/// old clip playing underneath and blends from it to the new one over that
/// time. Starting another clip during a fade fades from the clip that was
/// playing, dropping the one that was fading out — the pose may jump a
/// little when that happens (blending three clips is the upgrade path).
///
/// **Notifies** (D7) fire exactly once each time playback passes them, never
/// skipped or doubled: the interval covered by an update is half-open,
/// `[previous time, new time)`, so a notify on a frame boundary belongs to one
/// update only. Special cases:
/// - A clip that just started fires its notifies at time 0 on its first update
///   that moves time (an update with `dt` 0 or speed 0 fires nothing).
/// - A clip that doesn't loop fires notifies at its very end when it reaches it.
/// - In a looping clip a notify at exactly its duration fires once per pass, at
///   the end of that pass (the wrap includes the end; the next pass starts at 0).
///   Notifies at 0 and at the duration are separate notifies and both fire.
/// - A large `dt` that covers several passes of a looping clip fires every
///   pass's notifies, up to kMaxPassesPerUpdate passes; beyond that the time
///   skips ahead without firing (a hitch of many seconds).
/// - Only the clip being faded *in* fires notifies; the one fading out is silent.
namespace AnimationPlayback {

    /// Most full passes of a looping clip whose notifies one Advance() fires.
    constexpr uint32_t kMaxPassesPerUpdate = 4;

    /// The playback state of one entity. Plain data: step 3 keeps it in the
    /// nox.Animator's Transient fields.
    struct State {
        AssetID clip;                 ///< The clip playing (fading in); INVALID_ASSET: none.
        float   time         = 0.f;   ///< Seconds into #clip.
        bool    loop         = true;  ///< Whether #clip loops.
        float   speed        = 1.f;   ///< Playback rate; negative counts as 0.
        bool    started      = false; ///< False until #clip's first Advance that moves time (time-0 notifies are due).

        AssetID fadingOut;            ///< The clip fading out; INVALID_ASSET: no fade.
        float   fadingOutTime = 0.f;  ///< Seconds into #fadingOut.
        bool    fadingOutLoop = true; ///< Whether #fadingOut loops.
        float   fadeElapsed   = 0.f;  ///< Seconds of the fade so far.
        float   fadeDuration  = 0.f;  ///< Length of the fade; 0: no fade.
    };

    /// Starts @p clip. The same clip again only updates @p loop (it isn't restarted).
    /// @param state     The entity's state.
    /// @param clip      The clip to play; INVALID_ASSET stops playback (rest pose).
    /// @param loop      Whether it loops.
    /// @param crossfade Seconds to blend from what was playing; 0 or less (or nothing playing) switches at once.
    /// @return True if a different clip was started.
    bool Play(State& state, AssetID clip, bool loop, float crossfade);

    /// Advances time and collects the notifies passed.
    /// @param state     The entity's state.
    /// @param clip      The loaded data of state.clip, or nullptr when it isn't loaded (time then stands still).
    /// @param fadingOut The loaded data of state.fadingOut, or nullptr.
    /// @param dt        Seconds since the last update; negative or not finite counts as 0.
    /// @param[out] notifies Notifies passed are appended, in the order they were passed; may be null.
    void Advance(State& state, const AnimationClipAsset* clip, const AnimationClipAsset* fadingOut, float dt,
                 std::vector<FiredNotify>* notifies);

    /// How far the fade has got: 1 when there is no fade.
    /// @param state The entity's state.
    /// @return The weight of state.clip against state.fadingOut, in [0, 1].
    float FadeWeight(const State& state);

    /// Builds the entity's pose: samples the clip (and the one fading out),
    /// blends them, and fills the model and skinning matrices and the bounds.
    ///
    /// A clip that isn't loaded or doesn't fit the skeleton (AnimationPose::Fits)
    /// counts as no clip: no clip at all gives the rest pose.
    /// @param state     The entity's state.
    /// @param clip      The loaded data of state.clip, or nullptr.
    /// @param fadingOut The loaded data of state.fadingOut, or nullptr.
    /// @param skeleton  The skeleton of the entity's mesh.
    /// @param[out] pose Filled in; resized to the skeleton (AnimationPoses::Acquire does that).
    /// @param scratch   Working space, reused between calls to avoid allocations.
    void BuildPose(const State& state, const AnimationClipAsset* clip, const AnimationClipAsset* fadingOut,
                   const SkeletonAsset& skeleton, EntityPose& pose, std::vector<NoxJointPose>& scratch);

} // namespace AnimationPlayback