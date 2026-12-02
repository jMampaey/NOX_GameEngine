#pragma once

#include "../native_component.hpp"
#include "animator_component.hpp"

// ── nox.Animator (Skeletal animation, step 3) ──────────────────────────────
// Plays animation clips on the entity's skinned mesh; AnimationSystem runs it
// in PlaySession. The struct and its name live in animator_component.hpp
// (AnimatorDesc), so game.dll can Get<> it; this header adds the field list,
// metadata and the native-table entry.
//
// The playback state (playing .. fadeDuration) is Transient: never in
// .noxscene, so every Play starts the clip from the beginning.
//
// Order 47: after nox.CharacterController (45), before nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(AnimatorComponent, 47, clip, speed, loop, crossfade, playing, time, started, fadingOut,
                            fadingOutTime, fadingOutLoop, fadeElapsed, fadeDuration)
NOX_META(AnimatorComponent) {
    r.Icon("person-standing");
    r.Meta(&AnimatorComponent::clip).Asset(AssetType::AnimationClip).Tooltip("The clip to play while playing");
    r.Meta(&AnimatorComponent::speed).Range(0.f, 4.f).Tooltip("Playback rate; 1 is normal speed");
    r.Meta(&AnimatorComponent::loop).Tooltip("Wrap at the end instead of holding the last frame");
    r.Meta(&AnimatorComponent::crossfade).Range(0.f, 2.f)
        .Tooltip("Seconds to blend from the previous clip when the clip changes");

    r.Meta(&AnimatorComponent::playing).Transient();
    r.Meta(&AnimatorComponent::time).Transient();
    r.Meta(&AnimatorComponent::started).Transient();
    r.Meta(&AnimatorComponent::fadingOut).Transient();
    r.Meta(&AnimatorComponent::fadingOutTime).Transient();
    r.Meta(&AnimatorComponent::fadingOutLoop).Transient();
    r.Meta(&AnimatorComponent::fadeElapsed).Transient();
    r.Meta(&AnimatorComponent::fadeDuration).Transient();
}