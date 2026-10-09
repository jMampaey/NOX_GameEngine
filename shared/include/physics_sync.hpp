#pragma once

#include "i_physics.hpp"
#include "i_scene.hpp"

#include <vector>

// ── PhysicsSync ────────────────────────────────────────────────────────────
//
// Connects scene entities to the physics world while the scene is being
// simulated (Play mode):
//
//   Begin(scene, physics) — one body per ROOT entity with a rigidbody, created
//                           at the entity's position and rotation, and one
//                           character per ROOT entity with a
//                           nox.CharacterController, at its position (feet).
//                           Parented ones are skipped with a warning (Decision
//                           9: bodies live in world space, the scene stores
//                           local transforms). An entity with both gets only
//                           the character, with a warning. Collider sizes come
//                           from the component, not from the entity's scale.
//   Step(dt)              — one fixed step (Phase 29 frame order):
//                             1. characters: gravity, jump, MoveCharacter
//                             2. the physics world steps (rigidbodies)
//                             3. dynamic bodies and characters write their
//                                position back into their entities; the
//                                character's runtime fields (velocity,
//                                grounded) are filled in
//                           Static and kinematic entities are left as they are.
//   OnTransformEdited(e)  — the inspector moved an entity: teleport its body
//                           or character there (and zero its velocity).
//   End()                 — destroys every body and character it created.
//
// Bodies and characters only exist between Begin and End; the scene never
// stores a physics ID (Decision 1). Main thread only.
//
// Part of engine.systems.objects (editor, tests and game.exe).

// ── CharacterMotion (Phase 29, Step 3) ─────────────────────────────────────
// The velocity a character moves with this step — gravity and jumping live
// here, on the engine side, not in the physics module (Decision 2):
//   - horizontal: the component's moveVelocity (x, z); its y is ignored
//   - on walkable ground and not moving up: vertical speed 0 (the physics
//     module's floor snapping keeps it on slopes and steps)
//   - otherwise (in the air, on steep ground, or still rising after a jump):
//     the previous vertical speed plus gravity.y x gravityScale x dt
//   - jumpSpeed > 0 is used up by this step: on the ground it becomes the
//     vertical speed (no gravity this step); in the air it is dropped
// Only gravity's y is used: characters stand upright.
namespace CharacterMotion {

    // Vertical speed above which a character touching the ground counts as
    // rising (it just jumped), not as standing on it (m/s)
    constexpr float kRisingSpeed = 0.1f;

    [[nodiscard]] bool IsGrounded(const CharacterState& state);

    // Clears controller.jumpSpeed
    [[nodiscard]] vec3 StepVelocity(CharacterControllerDesc& controller, const CharacterState& state,
                                    const vec3& gravity, float deltaTime);

} // namespace CharacterMotion

class PhysicsSync {
public:
    PhysicsSync() = default;
    ~PhysicsSync() { End(); }

    PhysicsSync(const PhysicsSync&)            = delete;
    PhysicsSync& operator=(const PhysicsSync&) = delete;

    // The gravity characters fall with (rigidbodies use the physics world's).
    // PlaySession passes the project's gravity. Kept across Begin / End.
    void SetGravity(const vec3& gravity) { m_gravity = gravity; }
    [[nodiscard]] const vec3& Gravity() const { return m_gravity; }

    // Creates the bodies and characters. Calls End() first if a previous Begin
    // is still active. Returns the number of BODIES created (characters:
    // CharacterCount()).
    uint32_t Begin(IScene* scene, IPhysics* physics);

    void Step(float deltaTime);
    void OnTransformEdited(EntityID entity);
    void End();

    [[nodiscard]] bool     IsActive() const { return m_physics != nullptr; }
    [[nodiscard]] uint32_t BodyCount() const { return static_cast<uint32_t>(m_bodies.size()); }
    [[nodiscard]] uint32_t CharacterCount() const { return static_cast<uint32_t>(m_characters.size()); }

    // The body / character created for an entity, or INVALID_BODY / INVALID_CHARACTER
    [[nodiscard]] BodyID      BodyOf(EntityID entity) const;
    [[nodiscard]] CharacterID CharacterOf(EntityID entity) const;

private:
    struct Binding {
        EntityID   entity;
        BodyID     body;
        MotionType motion;
    };

    struct CharacterBinding {
        EntityID    entity;
        CharacterID character;
    };

    void StepCharacters(float deltaTime);
    void ReadBackCharacters();

    IScene*                       m_scene   = nullptr;
    IPhysics*                     m_physics = nullptr;
    std::vector<Binding>          m_bodies;
    std::vector<CharacterBinding> m_characters;
    vec3                          m_gravity = {0.f, -9.81f, 0.f};
};