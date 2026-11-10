#include "player_animation.hpp"

#include <algorithm>

namespace {
    // ± around runThreshold: run starts above the upper edge and stops below
    // the lower one
    constexpr float kDeadZone = 0.2f;
}

float UpdatePlayerAnimation(PlayerAnimation& anim, AnimatorComponent& animator, const PlayerAnimationInput& input) {
    // ── Start an attack ────────────────────────────────────────────────────
    if (input.attackPressed && !anim.attacking && anim.attack.IsValid()) {
        anim.attacking      = true;
        anim.attackLastTime = -1.f;
        animator.clip       = anim.attack;
        animator.loop       = false;
    }

    // ── A running attack: done once its time stops moving ──────────────────
    // AnimationSystem holds a non-looping clip on its last frame, so the
    // time staying the same after it has started means the end was reached.
    // Until the change is picked up (playing is still the old clip) nothing
    // is measured.
    if (anim.attacking) {
        if (!(animator.clip == anim.attack)) {
            anim.attacking = false; // someone else changed the clip
        } else if (animator.playing == anim.attack && animator.started) {
            if (animator.time == anim.attackLastTime) anim.attacking = false;
            anim.attackLastTime = animator.time;
        }
        if (anim.attacking) return std::clamp(anim.attackMoveScale, 0.f, 1.f);
    }

    // ── Idle / run ─────────────────────────────────────────────────────────
    const bool  wasRunning = animator.clip == anim.run && anim.run.IsValid();
    const float edge       = anim.runThreshold * (wasRunning ? 1.f - kDeadZone : 1.f + kDeadZone);
    const bool  running    = input.horizontalSpeed > edge;
    const AssetID& wanted  = running ? anim.run : anim.idle;
    if (wanted.IsValid()) {
        animator.clip = wanted;
        animator.loop = true;
    }
    return 1.f;
}