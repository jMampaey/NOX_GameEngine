#pragma once

#include "i_module.hpp"
#include "types.hpp"

/// @file
/// Physics module interface (engine.physics, Jolt): rigid bodies, queries and characters.
///
/// ShapeType, MotionType, CollisionLayer and LayerMask live in types.hpp,
/// shared with IScene's RigidBodyComponent.

/// Identifies a rigid body.
using BodyID = uint32_t;

/// Returned by IPhysics::CreateBody on failure; also used for "no body".
constexpr auto INVALID_BODY = UINT32_MAX;

/// Description of a rigid body, passed to IPhysics::CreateBody.
///
/// POD, safe to cross the DLL boundary. Fill only the fields relevant to the shape:
/// - Box: #half_extents
/// - Sphere: #radius
/// - Capsule: #radius, #half_height
struct BodyDesc {
    ShapeType shape = ShapeType::Box; ///< Collider shape.
    vec3 position = {};               ///< World-space centre.
    vec3 rotation = {};               ///< World-space rotation, Euler degrees.
    vec3 half_extents = {};           ///< Box only: half size per axis.
    float radius = 0.5f;              ///< Sphere and Capsule.
    float half_height = 0.5f;         ///< Capsule only: half height of the cylindrical part, excluding the caps.
    float mass = 1.f;                 ///< Ignored for static bodies.
    bool is_static = false;           ///< Static bodies never move.
    bool is_kinematic = false;        ///< Kinematic bodies move by velocity only; ignored if #is_static is set.
    /// Collision layer. Auto = World for static bodies, Dynamic otherwise. A
    /// moving body on the World layer is moved to Dynamic with a warning:
    /// World doesn't collide with World, so it would fall through the level.
    CollisionLayer layer = CollisionLayer::Auto;
};

/// Closest hit of IPhysics::RayCast or IPhysics::SphereCast.
struct RayHit {
    /// The body that was hit; INVALID_BODY for non-body hits, e.g. characters.
    BodyID body     = INVALID_BODY;
    vec3   point    = {};  ///< World-space contact point on the surface that was hit.
    vec3   normal   = {};  ///< World-space surface normal at #point, pointing out of the surface.
    /// How far the ray or sphere centre travelled along the direction before
    /// the hit. For a sphere cast, that is one radius short of the wall.
    float  distance = 0.f;
};

/// Identifies a character controller.
using CharacterID = uint32_t;

/// Returned by IPhysics::CreateCharacter on failure.
constexpr CharacterID INVALID_CHARACTER = UINT32_MAX;

/// Description of a character controller, passed to IPhysics::CreateCharacter.
///
/// A character is a kinematic capsule (Jolt CharacterVirtual) moved by
/// velocity, with collide-and-slide, step climbing, a slope limit and floor
/// snapping. It is not a rigidbody: it pushes dynamic bodies but is never
/// pushed by them. Gravity and jumping are not applied by physics; the caller
/// adds them to the velocity passed to IPhysics::MoveCharacter.
struct CharacterDesc {
    vec3  position;              ///< Capsule bottom (feet), world space.
    float radius       = 0.35f;  ///< Capsule radius.
    float height       = 1.8f;   ///< Total height, feet to top; at least 2 x #radius.
    float maxSlope     = 50.f;   ///< Degrees; steeper ground counts as GroundState::OnSteepGround.
    float stepHeight   = 0.35f;  ///< Highest step walked up without jumping.
    float snapDistance = 0.3f;   ///< How far the character sticks to the floor walking down slopes and steps.
    CollisionLayer layer = CollisionLayer::Character; ///< Collision layer.
};

/// What a character is standing on.
enum class GroundState : uint32_t {
    InAir,          ///< Nothing underneath.
    OnGround,       ///< Standing on walkable ground.
    OnSteepGround   ///< Touching ground steeper than CharacterDesc::maxSlope; slides off it.
};

/// A character's state after its last move.
struct CharacterState {
    vec3        position;                  ///< Feet, world space.
    vec3        velocity;                  ///< After collisions: what the character really did.
    GroundState ground = GroundState::InAir; ///< What the character is standing on.
    vec3        groundNormal;              ///< Valid unless #ground is InAir.
};

/// Plain data about one physics body, used by the editor's collider overlay.
///
/// Safe to cross the DLL boundary.
struct DebugBodyInfo {
    vec3      position;       ///< World-space centre.
    vec3      eulerDegrees;   ///< World-space rotation (degrees, ZYX).
    ShapeType shape;          ///< Collider shape.
    /// Shape size. Box: half-extents per axis. Sphere: (radius, radius, radius).
    /// Capsule: (radius, half cylinder height + radius, radius).
    vec3      halfExtents;
    MotionType motionType;    ///< Static, dynamic or kinematic.
};

/// The physics world: rigid bodies, queries and character controllers.
///
/// Implemented by engine.physics on top of Jolt Physics. Rotations are Euler
/// degrees throughout.
struct IPhysics : IModule {
    /// Initialises the physics world. Must be called before any other method.
    /// @param gravity Gravity vector, e.g. (0, -9.81, 0).
    /// @return False if initialisation failed.
    virtual bool Init(const vec3& gravity) = 0;

    /// Advances the simulation.
    ///
    /// Call once per frame before reading back transforms.
    /// @param deltaTime Time to simulate, in seconds.
    virtual void Step(float deltaTime) = 0;

    /// @name Bodies
    /// @{

    /// Creates a rigid body.
    /// @param desc Body description.
    /// @return The new body, or INVALID_BODY on failure.
    virtual BodyID CreateBody(const BodyDesc& desc) = 0;

    /// Destroys a body and frees its resources. Safe with INVALID_BODY.
    /// @param id Body to destroy.
    virtual void DestroyBody(BodyID id) = 0;

    /// Sets a body's linear velocity.
    ///
    /// Works on dynamic and kinematic bodies; no-op on static bodies.
    /// @param id       Body to change.
    /// @param velocity New velocity in world space.
    virtual void SetVelocity(BodyID id, const vec3& velocity) = 0;

    /// Reads a body's world transform after the most recent Step().
    /// @param id               Body to query.
    /// @param[out] outPosition Receives the position; may be null.
    /// @param[out] outRotation Receives the rotation in Euler degrees; may be null.
    virtual void GetTransform(BodyID id, vec3* outPosition, vec3* outRotation) = 0;

    /// Teleports a body, zeroing its linear and angular velocity.
    ///
    /// Use this to apply inspector edits without waiting for physics to converge.
    /// @param id           Body to move.
    /// @param position     New world-space position.
    /// @param eulerDegrees New world-space rotation.
    virtual void SetTransform(BodyID id, const vec3& position, const vec3& eulerDegrees) = 0;

    /// Changes gravity; takes effect on the next Step().
    /// @param gravity New gravity vector.
    virtual void SetGravity(const vec3& gravity) = 0;

    /// Collects debug info about the bodies in the world.
    ///
    /// Safe to call any time after Init(); does not step the simulation.
    /// Characters are listed as kinematic capsules.
    /// @param[out] outBuffer Receives the body info.
    /// @param maxCount       Capacity of @p outBuffer.
    /// @return Number of bodies written (at most @p maxCount).
    virtual uint32_t GetDebugBodies(DebugBodyInfo* outBuffer, uint32_t maxCount) = 0;

    /// @}

    /// @name Queries
    /// Both queries return the closest hit only and see the world as of the
    /// last Step(). The direction doesn't have to be normalised. A zero
    /// direction, `maxDistance <= 0` or an empty mask returns false. Only
    /// bodies whose layer bit is in the mask are hit.
    /// @{

    /// Casts a ray.
    /// @param from        Ray origin.
    /// @param dir         Ray direction; normalised internally.
    /// @param maxDistance Maximum distance along @p dir.
    /// @param mask        Layers that can be hit.
    /// @param[out] hit    Receives the closest hit; may be null if you only need yes/no.
    /// @return True if something was hit.
    virtual bool RayCast(const vec3& from, const vec3& dir, float maxDistance, LayerMask mask, RayHit* hit) = 0;

    /// Sweeps a sphere.
    ///
    /// A sphere that already overlaps something at @p from hits at distance 0.
    /// @param from        Start of the sphere centre.
    /// @param dir         Sweep direction; normalised internally.
    /// @param maxDistance Maximum distance along @p dir.
    /// @param radius      Sphere radius.
    /// @param mask        Layers that can be hit.
    /// @param[out] hit    Receives the closest hit; may be null if you only need yes/no.
    /// @return True if something was hit.
    virtual bool SphereCast(const vec3& from, const vec3& dir, float maxDistance, float radius, LayerMask mask,
                            RayHit* hit) = 0;

    /// @}

    /// @name Characters
    /// @{

    /// Creates a character controller.
    /// @param desc Character description.
    /// @return The new character, or INVALID_CHARACTER on failure (before Init(), bad sizes).
    virtual CharacterID CreateCharacter(const CharacterDesc& desc) = 0;

    /// Destroys a character. Safe with INVALID_CHARACTER or an ID that is already gone.
    /// @param id Character to destroy.
    virtual void DestroyCharacter(CharacterID id) = 0;

    /// Moves a character with a velocity: collide-and-slide, walk up steps, stick to the floor.
    ///
    /// Call from the fixed step, not per frame.
    /// @param id        Character to move.
    /// @param velocity  Desired velocity, including gravity and jumping.
    /// @param deltaTime Time to move for, in seconds.
    virtual void MoveCharacter(CharacterID id, const vec3& velocity, float deltaTime) = 0;

    /// Reads a character's state after its last move.
    /// @param id       Character to query.
    /// @param[out] out Receives position, velocity and ground state.
    virtual void GetCharacterState(CharacterID id, CharacterState* out) = 0;

    /// Teleports a character, zeroing its velocity.
    /// @param id       Character to move.
    /// @param position New feet position in world space.
    virtual void SetCharacterPosition(CharacterID id, const vec3& position) = 0;

    /// @}
};