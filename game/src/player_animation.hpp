#pragma once

#include "animator_component.hpp"
#include "reflection.hpp"

// ── game.PlayerAnimation (Skeletal animation, step 6) ──────────────────────
//
// Which clips the player's nox.Animator plays, and when. Put it on the same
// entity as the nox.Animator (the skinned mesh under "Player"), and pick the
// three clips in the Inspector.
//
//   - Idle / Run: picked from the player's horizontal speed, with a small
//     dead zone around runThreshold so standing still at the threshold doesn't
//     flicker between the two. Both loop.
//   - Attack: Attack pressed plays it once (no loop); movement is scaled by
//     attackMoveScale while it plays. When it has reached its end (its time no
//     longer moves), idle or run take over again with the Animator's crossfade.
//     A notify named "Hit" in the clip arrives as EVENT_ANIMATION_NOTIFY.
//
// The decision is UpdatePlayerAnimation (player_animator.hpp: no scene, no
// input), so it can be tested on its own; GameModule feeds it.

struct PlayerAnimation {
    AssetID idle;                    ///< Looping clip while standing.
    AssetID run;                     ///< Looping clip while moving.
    AssetID attack;                  ///< Played once on Attack.
    float   runThreshold    = 0.5f;  ///< m/s of horizontal speed between idle and run.
    float   attackMoveScale = 0.3f;  ///< Movement while attacking, 0 (rooted) .. 1 (full speed).

    // Runtime (Transient): kept across a game.dll reload, never saved
    bool  attacking      = false; ///< The attack clip was requested and hasn't finished.
    float attackLastTime = -1.f;  ///< The Animator's time on the previous update, while attacking.
};
NOX_COMPONENT(PlayerAnimation, "game.PlayerAnimation", idle, run, attack, runThreshold, attackMoveScale, attacking,
              attackLastTime)
NOX_META(PlayerAnimation) {
    r.Meta(&PlayerAnimation::idle).Asset(AssetType::AnimationClip).Tooltip("Looping clip while standing still");
    r.Meta(&PlayerAnimation::run).Asset(AssetType::AnimationClip).Tooltip("Looping clip while moving");
    r.Meta(&PlayerAnimation::attack).Asset(AssetType::AnimationClip)
        .Tooltip("Played once when Attack is pressed. Add a 'Hit' notify in its model's Import Settings.");
    r.Meta(&PlayerAnimation::runThreshold).Range(0.05f, 20.f).Tooltip("Horizontal speed (m/s) that switches to run");
    r.Meta(&PlayerAnimation::attackMoveScale).Range(0.f, 1.f).Tooltip("How fast the player moves while attacking");
    r.Meta(&PlayerAnimation::attacking).Transient();
    r.Meta(&PlayerAnimation::attackLastTime).Transient();
}