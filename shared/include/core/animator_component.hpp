#pragma once

#include "asset_id.hpp"

/// @file
/// The nox.Animator component's data, shared with game.dll (Skeletal animation, step 3).

/// Plays animation clips on a skinned mesh (nox.Animator).
///
/// Put it on the entity that has the skinned nox.Mesh. While playing,
/// AnimationSystem (run by PlaySession every frame, after the game update)
/// advances the clip, blends a crossfade and builds the entity's pose. In Edit
/// mode nothing advances.
///
/// **Game code** switches clips by writing #clip (and #loop / #speed); the
/// change is picked up on the next animation update and crossfades over
/// #crossfade seconds:
/// @code
/// if (auto* animator = scene->Get<AnimatorComponent>(player)) {
///     animator->clip = running ? runClip : idleClip;
/// }
/// @endcode
/// Notifies in the clip arrive as EVENT_ANIMATION_NOTIFY (animation_events.hpp).
///
/// The runtime fields are Transient: hidden in the Inspector, never saved,
/// so every Play starts the clip from the beginning; game.dll hot reload keeps
/// them. Game code may read them but should not write them.
struct AnimatorDesc {
    /// @name Authored
    /// @{
    AssetID clip;               ///< The clip to play; none plays the rest pose.
    float   speed     = 1.f;    ///< Playback rate; 1 is normal speed, 0 holds the current frame.
    bool    loop      = true;   ///< Wraps at the end; otherwise holds the last frame.
    float   crossfade = 0.2f;   ///< Seconds to blend from the previous clip when #clip changes; 0 cuts.
    /// @}

    /// @name Runtime, engine-owned
    /// @{
    AssetID playing;              ///< The clip currently playing (#clip once the change was picked up).
    float   time          = 0.f;  ///< Seconds into #playing.
    bool    started       = false; ///< #time has moved since #playing started (notifies at 0 fired).
    AssetID fadingOut;            ///< The clip being faded out, or none.
    float   fadingOutTime = 0.f;  ///< Seconds into #fadingOut.
    bool    fadingOutLoop = true; ///< Whether #fadingOut loops.
    float   fadeElapsed   = 0.f;  ///< Seconds of the crossfade done.
    float   fadeDuration  = 0.f;  ///< Length of the crossfade; 0 when not fading.
    /// @}
};

/// The component type name for AnimatorDesc.
using AnimatorComponent = AnimatorDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const AnimatorDesc*) {
    return "nox.Animator";
}
/// @endcond