#pragma once

#include "attack.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "nox_anim.hpp"

// ── AttackLogic (Physics triggers and a first attack, step 5) ──────────────
// What game.Attack does, without input or the game module: the hit window
// from notifies, the swept hitbox, and what a hit does. See attack.hpp.
namespace AttackLogic {

    constexpr uint32_t kHitStart = NoxNotifyHash("HitStart"); ///< Opens the hit window.
    constexpr uint32_t kHitEnd   = NoxNotifyHash("HitEnd");   ///< Closes it after one more sweep.

    /// An entity hit for the first time this swing.
    struct Hit {
        EntityID entity = INVALID_ENTITY; ///< What was hit.
        BodyID   body   = INVALID_BODY;   ///< Its body, or INVALID_BODY for a character.
        vec3     point;                   ///< Where, in world space.
    };

    /// An animation notify on the attacker's animator: HitStart opens the
    /// window (and forgets last swing's hits), HitEnd lets it close.
    void OnNotify(Attack& attack, uint32_t nameHash);

    /// The layers the attack can hit (hitDynamic / hitEnemies / hitCharacters).
    [[nodiscard]] LayerMask MaskOf(const Attack& attack);

    /// One frame of an open window: sweeps the hitbox from its last pose to
    /// this one and returns what it hit for the first time this swing.
    ///
    /// Nothing happens while the window is closed. The first sweep after
    /// HitStart has no last pose and is an overlap test. After HitEnd, this
    /// sweep is the last one. Hits without an entity (NO_USER_DATA), the
    /// attacker and its parents are skipped.
    /// @param attack    The attack; its runtime fields are updated.
    /// @param physics   The physics world.
    /// @param scene     The scene (for the attacker's parents).
    /// @param attacker  The entity with the game.Attack.
    /// @param position  The hitbox's world position now.
    /// @param rotation  Its world rotation now, Euler degrees.
    /// @param deltaTime Seconds since the last call.
    /// @param[out] out  Receives up to @p max hits.
    /// @param max       Capacity of @p out.
    /// @return Hits written.
    uint32_t Sweep(Attack& attack, IPhysics& physics, IScene& scene, EntityID attacker, const vec3& position,
                   const vec3& rotation, float deltaTime, Hit* out, uint32_t max);

    /// What a hit does: damage to the target's game.Health (unless it is
    /// invulnerable; never below 0), and for a dynamic body an impulse away
    /// from @p from, flattened, plus knockbackUp upwards.
    /// @param from The attacker's world position.
    void Apply(IScene& scene, IPhysics& physics, const Attack& attack, const vec3& from, const Hit& hit);

} // namespace AttackLogic