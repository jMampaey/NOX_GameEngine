#pragma once

#include "animator_component.hpp"
#include "player_animation.hpp"

// ── The player's clip choice (Skeletal animation, step 6) ──────────────────
// What game.PlayerAnimation does each frame, without a scene or input: the
// caller passes the speed and the Attack press, and gets back how much to
// scale the movement by. See components/player_animation.hpp.

/// What the player's animation should do this frame.
struct PlayerAnimationInput {
    float horizontalSpeed = 0.f;   ///< m/s, from the character controller's velocity.
    bool  attackPressed   = false; ///< Attack went down this frame.
};

/// Writes the clip to play into @p animator (clip and loop) and updates the
/// attack state in @p anim.
/// @return The factor to scale the requested movement by (attackMoveScale
///         while attacking, else 1).
float UpdatePlayerAnimation(PlayerAnimation& anim, AnimatorComponent& animator, const PlayerAnimationInput& input);