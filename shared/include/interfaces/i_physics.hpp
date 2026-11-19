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

/// "No user data" in BodyDesc::user_data, CharacterDesc::userData and ShapeHit::userData.
constexpr uint64_t NO_USER_DATA = UINT64_MAX;

/// Which collision layers collide with which, passed to IPhysics::SetCollisionMatrix.
///
/// One LayerMask row per real layer: bit b of `rows[a]` is set when layers a
/// and b collide. Always symmetric: Set() writes both cells. Bodies on a pair
/// that doesn't collide pass through each other; a character passes through
/// what its layer doesn't collide with. Queries don't use it: they filter by
/// their own LayerMask.
///
/// POD, safe to cross the DLL boundary. The project setting
/// settings.Project.Collision is turned into one by
/// ProjectSettings::CollisionMatrixFrom.
struct CollisionMatrix {
    LayerMask rows[COLLISION_LAYER_COUNT] = {}; ///< Row per CollisionLayer; see the struct description.

    /// The engine's default matrix: everything collides, except World with
    /// World (static geometry needs no contacts) and Trigger with World and
    /// with Trigger (triggers only report moving things).
    /// @return The default matrix.
    static constexpr CollisionMatrix Default() {
        CollisionMatrix m;
        for (uint32_t a = 0; a < COLLISION_LAYER_COUNT; ++a) m.rows[a] = LAYER_MASK_ALL;
        m.Set(CollisionLayer::World, CollisionLayer::World, false);
        m.Set(CollisionLayer::World, CollisionLayer::Trigger, false);
        m.Set(CollisionLayer::Trigger, CollisionLayer::Trigger, false);
        return m;
    }

    /// @param a A real layer. @param b A real layer.
    /// @return True if the two layers collide; false for Auto or an unknown layer.
    [[nodiscard]] constexpr bool Collides(const CollisionLayer a, const CollisionLayer b) const {
        const auto ia = static_cast<uint32_t>(a), ib = static_cast<uint32_t>(b);
        return ia < COLLISION_LAYER_COUNT && ib < COLLISION_LAYER_COUNT && (rows[ia] & (1u << ib)) != 0;
    }

    /// Sets whether two layers collide, in both cells. Auto or an unknown layer is ignored.
    /// @param a A real layer. @param b A real layer. @param collide The new value.
    constexpr void Set(const CollisionLayer a, const CollisionLayer b, const bool collide) {
        const auto ia = static_cast<uint32_t>(a), ib = static_cast<uint32_t>(b);
        if (ia >= COLLISION_LAYER_COUNT || ib >= COLLISION_LAYER_COUNT) return;
        if (collide) {
            rows[ia] |= 1u << ib;
            rows[ib] |= 1u << ia;
        } else {
            rows[ia] &= ~(1u << ib);
            rows[ib] &= ~(1u << ia);
        }
    }

    /// @return True if every pair has the same value both ways round, and no bits outside the real layers are set.
    [[nodiscard]] constexpr bool IsSymmetric() const {
        for (uint32_t a = 0; a < COLLISION_LAYER_COUNT; ++a) {
            if ((rows[a] & ~LAYER_MASK_ALL) != 0) return false;
            for (uint32_t b = 0; b < COLLISION_LAYER_COUNT; ++b)
                if (((rows[a] >> b) & 1u) != ((rows[b] >> a) & 1u)) return false;
        }
        return true;
    }

    /// @param o Matrix to compare with. @return True if every row is equal.
    constexpr bool operator==(const CollisionMatrix& o) const {
        for (uint32_t a = 0; a < COLLISION_LAYER_COUNT; ++a)
            if (rows[a] != o.rows[a]) return false;
        return true;
    }
    /// @param o Matrix to compare with. @return True if any row differs.
    constexpr bool operator!=(const CollisionMatrix& o) const { return !(*this == o); }
};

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
    /// The shape's centre relative to #position, in the body's local space
    /// (it turns with the body). A dynamic body's centre of mass follows it.
    vec3 offset = {};
    float mass = 1.f;                 ///< Ignored for static bodies.
    bool is_static = false;           ///< Static bodies never move.
    bool is_kinematic = false;        ///< Kinematic bodies move by velocity only; ignored if #is_static is set.
    /// A sensor: detects what overlaps it (ContactEvent::sensorA / sensorB)
    /// but pushes nothing and is pushed by nothing. Always static and on the
    /// Trigger layer: #is_static, #is_kinematic, #mass and #layer are ignored.
    /// Sees dynamic bodies and characters, as far as the collision matrix's
    /// Trigger row lets it.
    bool is_sensor = false;
    /// Anything the creator wants back from queries (ShapeHit::userData).
    /// PhysicsSync stores the body's EntityID here.
    uint64_t user_data = NO_USER_DATA;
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

/// A query shape for IPhysics::SweepShape, centred on the pose it is swept with.
///
/// POD, safe to cross the DLL boundary. Fill only the fields relevant to the shape:
/// - Box: #halfExtents
/// - Sphere: #radius
/// - Capsule: #radius, #halfHeight (along local Y)
struct QueryShape {
    ShapeType shape       = ShapeType::Box;     ///< Shape type.
    vec3      halfExtents = {0.5f, 0.5f, 0.5f}; ///< Box only: half size per axis.
    float     radius      = 0.5f;               ///< Sphere and Capsule.
    float     halfHeight  = 0.5f;               ///< Capsule only: half the cylinder part.
};

/// One thing touched by IPhysics::SweepShape.
///
/// Exactly one of #body and #character is valid.
struct ShapeHit {
    BodyID      body      = INVALID_BODY;      ///< The body touched, or INVALID_BODY for a character.
    CharacterID character = INVALID_CHARACTER; ///< The character touched, or INVALID_CHARACTER for a body.
    vec3        point     = {};                ///< World-space contact point on the thing touched.
    vec3        normal    = {};                ///< World-space normal at #point, pointing out of the thing touched.
    /// Where along the sweep it was first touched: 0 at the start pose, 1 at the end pose.
    float       fraction  = 0.f;
    /// BodyDesc::user_data or CharacterDesc::userData of what was touched.
    /// For bodies and characters PhysicsSync made, the EntityID.
    uint64_t    userData  = NO_USER_DATA;
};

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
    /// Anything the creator wants back from queries (ShapeHit::userData).
    /// PhysicsSync stores the character's EntityID here.
    uint64_t userData = NO_USER_DATA;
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

/// Whether two things started or stopped touching (ContactEvent).
enum class ContactKind : uint32_t {
    Begin, ///< They started touching.
    End    ///< They stopped touching (or one of them was destroyed).
};

/// Two bodies or characters started or stopped touching, from IPhysics::DrainContacts.
///
/// Each side is a body or a character: exactly one of #bodyA and #characterA
/// is valid, and the same for B. Which side is A is arbitrary.
struct ContactEvent {
    ContactKind kind       = ContactKind::Begin; ///< Begin or End.
    BodyID      bodyA      = INVALID_BODY;       ///< Side A's body, or INVALID_BODY for a character.
    CharacterID characterA = INVALID_CHARACTER;  ///< Side A's character, or INVALID_CHARACTER for a body.
    BodyID      bodyB      = INVALID_BODY;       ///< Side B's body, or INVALID_BODY for a character.
    CharacterID characterB = INVALID_CHARACTER;  ///< Side B's character, or INVALID_CHARACTER for a body.
    bool        sensorA    = false;              ///< Side A is a sensor (BodyDesc::is_sensor): B entered or left it.
    bool        sensorB    = false;              ///< Side B is a sensor: A entered or left it.
    vec3        point;  ///< Begin: world-space contact point on A's surface. End: zero.
    vec3        normal; ///< Begin: world-space contact normal, pointing from A towards B. End: zero.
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
    bool       sensor = false; ///< A sensor (trigger volume): drawn in its own colour.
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

    /// Gives a dynamic body an instant change in momentum at its centre of mass.
    ///
    /// The velocity changes by @p impulse / mass on the next Step(); a
    /// sleeping body is woken. No-op on static and kinematic bodies and on
    /// unknown IDs.
    ///
    /// Not pure, so fakes written before it existed still compile.
    /// @param id      Body to push.
    /// @param impulse World-space impulse, in kg·m/s.
    virtual void AddImpulse(BodyID id, const vec3& impulse) {
        (void)id;
        (void)impulse;
    }

    /// Sets which layers collide with which.
    ///
    /// Takes effect on the next Step() and the next MoveCharacter(). Bodies
    /// asleep on something they no longer collide with are woken, so they
    /// fall instead of floating. Call between steps, never during one. A
    /// matrix that isn't symmetric is made symmetric (a pair collides if
    /// either cell says so), with a warning.
    ///
    /// Not pure, so fakes written before it existed still compile.
    /// @param matrix The new matrix.
    virtual void SetCollisionMatrix(const CollisionMatrix& matrix) { (void)matrix; }

    /// Returns the matrix in use.
    /// @return The last matrix passed to SetCollisionMatrix(), or CollisionMatrix::Default().
    [[nodiscard]] virtual CollisionMatrix GetCollisionMatrix() const { return CollisionMatrix::Default(); }

    /// @}

    /// @name Contacts
    /// @{

    /// Takes the contact events queued by the last Step() calls, oldest first.
    ///
    /// Jolt reports contacts on its worker threads during Step(); they wait in
    /// a queue until this is called on the main thread. A pair gets one Begin
    /// when it starts touching and one End when it stops, however many
    /// contact points it has in between; a pair that falls asleep touching
    /// stays begun. Pairs whose layers don't collide (SetCollisionMatrix)
    /// never touch. A character only reports contacts with dynamic bodies
    /// (its capsule is kinematic): standing on the floor is no contact.
    ///
    /// Destroying a body ends its contacts silently: no End is queued for it.
    ///
    /// Not pure, so fakes written before it existed still compile.
    /// @param[out] outEvents Receives up to @p maxEvents events, which leave the
    ///                       queue; null to only count what is queued.
    /// @param maxEvents      Capacity of @p outEvents.
    /// @return Events written, or the number queued when @p outEvents is null.
    virtual uint32_t DrainContacts(ContactEvent* outEvents, uint32_t maxEvents) {
        (void)outEvents;
        (void)maxEvents;
        return 0;
    }

    /// @}

    /// @name Queries
    /// All queries see the world as of the last Step(). Only bodies whose
    /// layer bit is in the mask are hit; an empty mask hits nothing.
    ///
    /// RayCast and SphereCast return the closest hit only. Their direction
    /// doesn't have to be normalised; a zero direction or
    /// `maxDistance <= 0` returns false.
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

    /// Sweeps a shape from one pose to another and returns everything it touches on the way.
    ///
    /// Made for melee hitboxes: pass the hitbox's pose at the previous fixed
    /// step and at this one, so nothing between the two is skipped however
    /// fast the swing is. Translation is swept exactly. Rotation can't be
    /// (Jolt casts a shape at one fixed rotation), so the path is split into
    /// pieces that each turn at most 15 degrees, with the rotation
    /// interpolated (slerp) between them: at most 8 pieces, so a turn of more
    /// than 120 degrees in one sweep uses bigger pieces and prints a warning.
    /// Equal poses make it a plain overlap test.
    ///
    /// The centre moves in a straight line between the two poses: an arc
    /// between them is only as fine as how often you sample the pose.
    ///
    /// - Things the shape overlaps at the start pose are hit at fraction 0.
    /// - Each body or character is reported once, at the point it was first
    ///   touched; hits are sorted by #ShapeHit::fraction.
    /// - Characters are hit through their capsule on their own layer.
    ///
    /// Not pure, so fakes written before it existed still compile.
    /// @param shape        Shape to sweep; sizes must be > 0.
    /// @param fromPosition World-space centre at the start.
    /// @param fromRotation World-space rotation at the start, Euler degrees.
    /// @param toPosition   World-space centre at the end.
    /// @param toRotation   World-space rotation at the end, Euler degrees.
    /// @param mask         Layers that can be hit.
    /// @param[out] outHits Receives the hits; may be null to only count them.
    /// @param maxHits      Capacity of @p outHits; extra hits (the latest ones) are dropped.
    /// @return Number of hits written (all of them when @p outHits is null).
    virtual uint32_t SweepShape(const QueryShape& shape, const vec3& fromPosition, const vec3& fromRotation,
                                const vec3& toPosition, const vec3& toRotation, LayerMask mask, ShapeHit* outHits,
                                uint32_t maxHits) {
        (void)shape; (void)fromPosition; (void)fromRotation; (void)toPosition; (void)toRotation;
        (void)mask; (void)outHits; (void)maxHits;
        return 0;
    }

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