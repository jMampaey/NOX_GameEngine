#include "attack_logic.hpp"
#include "health.hpp"

#include <algorithm>
#include <cmath>

namespace AttackLogic {

    void OnNotify(Attack& attack, const uint32_t nameHash) {
        if (nameHash == kHitStart) {
            attack.active      = true;
            attack.ending      = false;
            attack.hasPrevious = false; // the blade's pose before the window doesn't count
            attack.activeTime  = 0.f;
            attack.hitCount    = 0;
        } else if (nameHash == kHitEnd && attack.active) {
            attack.ending = true;
        }
    }

    LayerMask MaskOf(const Attack& attack) {
        LayerMask mask = 0;
        if (attack.hitDynamic) mask |= LayerBit(CollisionLayer::Dynamic);
        if (attack.hitEnemies) mask |= LayerBit(CollisionLayer::Enemy);
        if (attack.hitCharacters) mask |= LayerBit(CollisionLayer::Character);
        return mask;
    }

    namespace {
        // The attacker or one of its parents (the player's capsule above the body)
        bool IsSelf(IScene& scene, const EntityID attacker, const EntityID entity) {
            for (EntityID e = attacker; e != INVALID_ENTITY; e = scene.GetParent(e))
                if (e == entity) return true;
            return false;
        }

        bool AlreadyHit(const Attack& attack, const EntityID entity) {
            const uint32_t count = std::min(attack.hitCount, Attack::kMaxHits);
            return std::find(attack.hits, attack.hits + count, entity) != attack.hits + count;
        }

        void Close(Attack& attack) {
            attack.active      = false;
            attack.ending      = false;
            attack.hasPrevious = false;
        }
    } // namespace

    uint32_t Sweep(Attack& attack, IPhysics& physics, IScene& scene, const EntityID attacker, const vec3& position,
                   const vec3& rotation, const float deltaTime, Hit* out, const uint32_t max) {
        if (!attack.active) return 0;

        QueryShape shape;
        shape.shape       = ShapeType::Box;
        shape.halfExtents = attack.hitboxHalfExtents;

        const vec3& fromPosition = attack.hasPrevious ? attack.previousPosition : position;
        const vec3& fromRotation = attack.hasPrevious ? attack.previousRotation : rotation;

        ShapeHit       touched[32];
        const uint32_t count = physics.SweepShape(shape, fromPosition, fromRotation, position, rotation,
                                                  MaskOf(attack), touched, 32);

        uint32_t written = 0;
        for (uint32_t i = 0; i < count && written < max; ++i) {
            if (touched[i].userData == NO_USER_DATA) continue; // not one of the scene's entities
            const auto entity = static_cast<EntityID>(touched[i].userData);
            if (IsSelf(scene, attacker, entity) || AlreadyHit(attack, entity)) continue;
            if (attack.hitCount >= Attack::kMaxHits) break; // a full list: the rest of this swing hits nothing
            attack.hits[attack.hitCount++] = entity;
            out[written++] = {entity, touched[i].body, touched[i].point};
        }

        attack.previousPosition = position;
        attack.previousRotation = rotation;
        attack.hasPrevious      = true;
        attack.activeTime += deltaTime;
        if (attack.ending || attack.activeTime > Attack::kMaxWindow) Close(attack);
        return written;
    }

    void Apply(IScene& scene, IPhysics& physics, const Attack& attack, const vec3& from, const Hit& hit) {
        if (Health* health = scene.Get<Health>(hit.entity); health && !health->invulnerable)
            health->current = std::max(0.f, health->current - attack.damage);

        if (hit.body == INVALID_BODY) return; // characters aren't pushed
        mat4 world;
        scene.GetWorldTransform(hit.entity, &world);
        vec3 away = {world.m[3][0] - from.x, 0.f, world.m[3][2] - from.z};
        const float length = std::sqrt(away.x * away.x + away.z * away.z);
        away = length > 1e-4f ? away / length : vec3{};
        // AddImpulse ignores static and kinematic bodies
        physics.AddImpulse(hit.body, away * attack.knockback + vec3{0.f, attack.knockbackUp, 0.f});
    }

} // namespace AttackLogic