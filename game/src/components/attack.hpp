#pragma once

#include "reflection.hpp"
#include "types.hpp"

// ── game.Attack (Physics triggers and a first attack, D5 / D6) ─────────────
//
// A melee attack with a hit window, on the entity with the nox.Animator that
// plays the attack clip (the player's body). Nothing in the engine knows it.
//
//   - The window: the clip's "HitStart" notify opens it, "HitEnd" closes it
//     (add both in the model's Import Settings, Clips). While it is open,
//     every frame the hitbox is swept from where it was last frame to where
//     it is now (IPhysics::SweepShape), so a fast swing can't skip a target.
//   - The hitbox: a box of hitboxHalfExtents at the #hitbox entity — usually
//     a child with a nox.JointAttachment on the weapon hand — or at this
//     entity when none is set.
//   - A hit: each entity at most once per swing. It loses #damage from its
//     game.Health (unless invulnerable), and a dynamic body is pushed away
//     from the attacker with #knockback, plus #knockbackUp upwards.
//   - The attacker itself and its parents (the player's capsule) are never hit.
//
// The runtime fields are Transient: hidden, never saved, kept across a
// game.dll hot reload. The list of entities hit this swing isn't reflected
// (a reload in the middle of a swing can hit them once more).
//
// The rules are AttackLogic (attack_logic.hpp: no input, no game module), so
// they are tested on their own; GameModule feeds them.

struct Attack {
    EntityUUID hitbox;                                ///< The blade: its world pose is the hitbox's. None: this entity.
    vec3       hitboxHalfExtents = {0.08f, 0.5f, 0.08f}; ///< Box size, in the hitbox entity's axes.
    float      damage            = 25.f;              ///< Taken from game.Health per hit.
    float      knockback         = 4.f;               ///< Impulse away from the attacker (kg·m/s), dynamic bodies only.
    float      knockbackUp       = 1.5f;              ///< Upward part of the impulse (kg·m/s).
    bool       hitDynamic        = true;              ///< Props on the Dynamic layer can be hit.
    bool       hitEnemies        = true;              ///< Anything on the Enemy layer can be hit.
    bool       hitCharacters     = false;             ///< Anything on the Character layer can be hit (other players).

    // Runtime (Transient)
    bool     active           = false; ///< The hit window is open.
    bool     ending           = false; ///< HitEnd arrived: one more sweep up to the last pose, then closed.
    bool     hasPrevious      = false; ///< previousPosition / previousRotation hold last frame's pose.
    vec3     previousPosition;         ///< The hitbox's world position at the last sweep.
    vec3     previousRotation;         ///< Its world rotation (Euler degrees) at the last sweep.
    float    activeTime       = 0.f;   ///< Seconds the window has been open (closes after kMaxWindow).
    uint32_t hitCount         = 0;     ///< Entities in #hits.

    static constexpr uint32_t kMaxHits   = 16;  ///< Entities one swing can hit.
    static constexpr float    kMaxWindow = 2.f; ///< Seconds; a window whose HitEnd never comes closes after this.
    EntityID hits[kMaxHits] = {};               ///< Hit this swing (not reflected).
};
NOX_COMPONENT(Attack, "game.Attack", hitbox, hitboxHalfExtents, damage, knockback, knockbackUp, hitDynamic, hitEnemies,
              hitCharacters, active, ending, hasPrevious, previousPosition, previousRotation, activeTime, hitCount)
NOX_META(Attack) {
    r.Icon("sword");
    r.Meta(&Attack::hitbox).Tooltip("The blade, usually a child on the weapon hand (nox.JointAttachment). "
                                    "None: this entity");
    r.Meta(&Attack::hitboxHalfExtents).Range(0.01f, 10.f).Tooltip("Half the hitbox's size, in the blade's axes (m)");
    r.Meta(&Attack::damage).Range(0.f, 100000.f).Tooltip("Taken from the target's game.Health per hit");
    r.Meta(&Attack::knockback).Range(0.f, 1000.f).Tooltip("Push away from the attacker, dynamic bodies only (kg m/s)");
    r.Meta(&Attack::knockbackUp).Range(0.f, 1000.f).Tooltip("Upward part of the push (kg m/s)");
    r.Meta(&Attack::hitDynamic).Tooltip("Props on the Dynamic layer can be hit");
    r.Meta(&Attack::hitEnemies).Tooltip("Anything on the Enemy layer can be hit");
    r.Meta(&Attack::hitCharacters).Tooltip("Anything on the Character layer can be hit");

    r.Meta(&Attack::active).Transient();
    r.Meta(&Attack::ending).Transient();
    r.Meta(&Attack::hasPrevious).Transient();
    r.Meta(&Attack::previousPosition).Transient();
    r.Meta(&Attack::previousRotation).Transient();
    r.Meta(&Attack::activeTime).Transient();
    r.Meta(&Attack::hitCount).Transient();
}