#pragma once

#include "event_bus.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"

#include <vector>

/// @file
/// Connects scene entities to the physics world while a scene is simulated.

/// The velocity a character moves with each step.
///
/// Gravity and jumping live here, on the engine side, not in the physics module:
/// - Horizontal: the component's `moveVelocity` (x, z); its y is ignored.
/// - On walkable ground and not moving up: vertical speed 0 (the physics
///   module's floor snapping keeps it on slopes and steps).
/// - Otherwise (in the air, on steep ground, or still rising after a jump):
///   the previous vertical speed plus `gravity.y * gravityScale * dt`.
/// - `jumpSpeed > 0` is used up by the step: on the ground it becomes the
///   vertical speed (no gravity that step); in the air it is dropped.
///
/// Only gravity's y is used: characters stand upright.
namespace CharacterMotion {

    /// Vertical speed (m/s) above which a character touching the ground counts
    /// as rising (it just jumped), not as standing on it.
    constexpr float kRisingSpeed = 0.1f;

    /// Returns whether a character stands on walkable ground and isn't rising.
    /// @param state The character's state after its last move.
    /// @return True if grounded.
    [[nodiscard]] bool IsGrounded(const CharacterState& state);

    /// Computes the velocity for this step, following the rules above.
    /// @param[in,out] controller The character's component. `jumpSpeed` is cleared.
    /// @param state     The character's state after its last move.
    /// @param gravity   World gravity; only y is used.
    /// @param deltaTime Step length in seconds.
    /// @return The velocity to pass to IPhysics::MoveCharacter.
    [[nodiscard]] vec3 StepVelocity(CharacterControllerDesc& controller, const CharacterState& state,
                                    const vec3& gravity, float deltaTime);

} // namespace CharacterMotion

/// Connects scene entities to the physics world while the scene is being simulated (Play mode).
///
/// | Call                  | What it does |
/// |-----------------------|--------------|
/// | Begin()               | One body per root entity with a rigidbody, at the entity's position and rotation, and one character per root entity with a nox.CharacterController, at its position (feet). |
/// | Step()                | One fixed step; see below. |
/// | OnTransformEdited()   | The inspector moved an entity: teleport its body or character there and zero its velocity. |
/// | End()                 | Destroys every body and character it created. |
///
/// **Begin rules.** Parented entities are skipped with a warning: bodies live
/// in world space, the scene stores local transforms. An entity with both a
/// rigidbody and a character controller gets only the character, with a
/// warning. A root entity with a nox.Trigger gets a static sensor (BodyDesc::is_sensor)
/// on the Trigger layer, unless it also has a rigidbody or character
/// controller: then the trigger is skipped with a warning. Collider sizes
/// come from the component, not from the entity's scale.
///
/// **Step order.**
/// 1. Characters: gravity, jump, IPhysics::MoveCharacter.
/// 2. The physics world steps (rigidbodies).
/// 3. Dynamic bodies and characters write their position back into their
///    entities; the character's runtime fields (velocity, grounded) are filled in.
/// 4. The step's contacts (IPhysics::DrainContacts) are published as
///    EVENT_COLLISION_BEGIN / EVENT_COLLISION_END (physics_events.hpp), when
///    an event bus is set; contacts with a trigger's sensor as
///    EVENT_TRIGGER_ENTER / EVENT_TRIGGER_EXIT instead, if the trigger
///    reports the other side's layer (read from its component when the
///    contact happens, so edits while playing count). Contacts with something that isn't one of this
///    session's entities are dropped. Begin() and End() throw away whatever
///    is still queued, so a session never sees another one's contacts.
///
/// Static and kinematic entities are left as they are.
///
/// Bodies and characters only exist between Begin() and End(); the scene never
/// stores a physics ID. Part of engine.systems.objects (editor, tests and
/// game.exe). Main thread only.
class PhysicsSync {
public:
    PhysicsSync() = default;

    /// Calls End().
    ~PhysicsSync() { End(); }

    PhysicsSync(const PhysicsSync&)            = delete;
    PhysicsSync& operator=(const PhysicsSync&) = delete;

    /// Sets the gravity characters fall with.
    ///
    /// Rigidbodies use the physics world's gravity. PlaySession passes the
    /// project's gravity. Kept across Begin() and End().
    /// @param gravity Gravity vector; only y is used.
    void SetGravity(const vec3& gravity) { m_gravity = gravity; }

    /// Sets the bus collision events are published on. Kept across Begin() and End().
    /// @param events The bus, or null to drop contacts.
    void SetEventBus(EventBus* events) { m_events = events; }

    /// Returns the gravity characters fall with.
    /// @return The gravity set with SetGravity() (default (0, -9.81, 0)).
    [[nodiscard]] const vec3& Gravity() const { return m_gravity; }

    /// Creates the bodies and characters for a scene.
    ///
    /// Calls End() first if a previous Begin() is still active.
    /// @param scene   Scene to simulate.
    /// @param physics Physics world to create them in.
    /// @return Number of bodies created; see CharacterCount() for characters.
    uint32_t Begin(IScene* scene, IPhysics* physics);

    /// Runs one fixed step, in the order described above.
    /// @param deltaTime Step length in seconds.
    void Step(float deltaTime);

    /// Teleports an entity's body or character to its edited transform, zeroing its velocity.
    /// @param entity The entity that was moved by hand.
    void OnTransformEdited(EntityID entity);

    /// Destroys every body and character created by Begin().
    void End();

    /// Returns whether a session is running.
    /// @return True between Begin() and End().
    [[nodiscard]] bool     IsActive() const { return m_physics != nullptr; }

    /// @return Number of bodies created by Begin(), trigger sensors included.
    [[nodiscard]] uint32_t BodyCount() const { return static_cast<uint32_t>(m_bodies.size()); }

    /// @return Number of characters created by Begin().
    [[nodiscard]] uint32_t CharacterCount() const { return static_cast<uint32_t>(m_characters.size()); }

    /// Returns the body created for an entity.
    /// @param entity Entity to look up.
    /// @return The body, or INVALID_BODY.
    [[nodiscard]] BodyID      BodyOf(EntityID entity) const;

    /// Returns the character created for an entity.
    /// @param entity Entity to look up.
    /// @return The character, or INVALID_CHARACTER.
    [[nodiscard]] CharacterID CharacterOf(EntityID entity) const;

private:
    struct Binding {
        EntityID       entity;
        BodyID         body;
        MotionType     motion;
        CollisionLayer layer   = CollisionLayer::Dynamic; // resolved, as the physics module uses it
        bool           trigger = false;                   // a nox.Trigger's sensor
    };

    struct CharacterBinding {
        EntityID    entity;
        CharacterID character;
    };

    void StepCharacters(float deltaTime);
    void ReadBackCharacters();
    void PublishContacts();
    void DiscardContacts();
    [[nodiscard]] EntityID EntityOf(BodyID body, CharacterID character) const;
    [[nodiscard]] CollisionLayer LayerOf(BodyID body) const; // a character: Character
    void PublishTrigger(const ContactEvent& contact);

    IScene*                       m_scene   = nullptr;
    IPhysics*                     m_physics = nullptr;
    std::vector<Binding>          m_bodies;
    std::vector<CharacterBinding> m_characters;
    vec3                          m_gravity = {0.f, -9.81f, 0.f};
    EventBus*                     m_events  = nullptr;
};