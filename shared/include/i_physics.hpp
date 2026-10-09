#pragma once

#include "i_module.hpp"
#include "types.hpp"

// ── BodyID ─────────────────────────────────────────────────────────────────
using BodyID = uint32_t;
constexpr auto INVALID_BODY = UINT32_MAX;

// ShapeType, MotionType, CollisionLayer and LayerMask live in types.hpp
// (shared with IScene's RigidBodyComponent).

// ── BodyDesc ───────────────────────────────────────────────────────────────
// POD descriptor passed to CreateBody. Safe to cross the DLL boundary.
// Fill only the fields relevant to your chosen shape:
//   Box     — half_extents
//   Sphere  — radius
//   Capsule — radius, half_height
// layer: Auto = World for static bodies, Dynamic otherwise. A moving body on
// the World layer is moved to Dynamic with a warning (World doesn't collide
// with World, so it would fall through the level).
struct BodyDesc {
    ShapeType shape = ShapeType::Box;
    vec3 position = {};
    vec3 rotation = {}; // Euler degrees
    vec3 half_extents = {}; // Box only
    float radius = 0.5f; // Sphere and Capsule
    float half_height = 0.5f; // Capsule only
    float mass = 1.f; // Ignored for static bodies
    bool is_static = false; // Static bodies are unmovable
    bool is_kinematic = false; // Kinematic bodies move by velocity only; ignored if is_static is set
    CollisionLayer layer = CollisionLayer::Auto;
};

// ── RayHit ─────────────────────────────────────────────────────────────────
// Closest hit of a RayCast / SphereCast (Phase 29, Decision 5).
//   body     — the body that was hit (INVALID_BODY for non-body hits, e.g.
//              characters from Step 2)
//   point    — world-space contact point on the surface that was hit
//   normal   — world-space surface normal at that point, pointing out of it
//   distance — how far the ray / sphere centre travelled along dir before
//              the hit. For a sphere cast that is "a radius short" of a wall.
struct RayHit {
    BodyID body     = INVALID_BODY;
    vec3   point    = {};
    vec3   normal   = {};
    float  distance = 0.f;
};

// ── Characters (Phase 29, Step 2) ──────────────────────────────────────────
// A kinematic capsule (Jolt CharacterVirtual) moved by velocity with
// collide-and-slide, step climbing, a slope limit and floor snapping. It is
// not a rigidbody: it pushes dynamic bodies but is never pushed by them.
// Gravity and jumping are NOT applied here — the caller puts them in the
// velocity it passes to MoveCharacter (CharacterSync, Decision 2).
using CharacterID = uint32_t;
constexpr CharacterID INVALID_CHARACTER = UINT32_MAX;

struct CharacterDesc {
    vec3  position;              // capsule bottom (feet), world space
    float radius       = 0.35f;
    float height       = 1.8f;   // total, feet to top; at least 2 x radius
    float maxSlope     = 50.f;   // degrees; steeper ground counts as OnSteepGround
    float stepHeight   = 0.35f;  // highest step walked up without jumping
    float snapDistance = 0.3f;   // stick to the floor walking down slopes and steps
    CollisionLayer layer = CollisionLayer::Character;
};

enum class GroundState : uint32_t {
    InAir,          // nothing underneath
    OnGround,       // standing on walkable ground
    OnSteepGround   // touching ground steeper than maxSlope: slides off it
};

struct CharacterState {
    vec3        position;      // feet, world space
    vec3        velocity;      // after collisions (what the character really did)
    GroundState ground = GroundState::InAir;
    vec3        groundNormal;  // valid unless InAir
};

// ── DebugBodyInfo ──────────────────────────────────────────────────────────
// Plain data about one physics body, safe to cross the DLL boundary.
// Used by the editor to draw debug collider overlays.
struct DebugBodyInfo {
    vec3      position;       // world-space centre
    vec3      eulerDegrees;   // world-space rotation (degrees, ZYX)
    ShapeType shape;          // which shape type this body uses
    vec3      halfExtents;    // Box: half-extents per axis
                              // Sphere: (radius, radius, radius)
                              // Capsule: (radius, halfHeightOfCylinder+radius, radius)
    MotionType motionType;    // static / dynamic / kinematic
};

// ── IPhysics ───────────────────────────────────────────────────────────────
struct IPhysics : IModule {
    // Initialize the physics world with a gravity vector
    // Must be called before any other method
    virtual bool Init(const vec3& gravity) = 0;

    // Advance the simulation by delta time seconds
    // Call once per frame before reading back transforms
    virtual void Step(float deltaTime) = 0;

    // Create a rigid body for a descriptor
    // Returns INVALID_BODY on failure
    virtual BodyID CreateBody(const BodyDesc& desc) = 0;

    // Destroy a body and free its resources
    // Safe to call with INVALID_BODY
    virtual void DestroyBody(BodyID id) = 0;

    // Set the linear velocity of a dynamic body
    // Works on dynamic and kinematic bodies; no-op on static bodies
    virtual void SetVelocity(BodyID id, const vec3& velocity) = 0;

    // Read back the world-space position and rotation (Euler degrees)
    // after the most recent Step(). outPosition and outRotation may
    // each be nullptr if you only need one of them
    virtual void GetTransform(BodyID id, vec3* outPosition, vec3* outRotation) = 0;

    // Teleport a body to a new position and rotation (Euler degrees),
    // zeroing its linear and angular velocity. Use this to apply
    // inspector edits without waiting for physics to converge.
    virtual void SetTransform(BodyID id, const vec3& position, const vec3& eulerDegrees) = 0;

    // Change gravity at runtime - takes effect on the next Step()
    virtual void SetGravity(const vec3& gravity) = 0;

    // Populate outBuffer with debug info for up to maxCount bodies.
    // Returns the number of bodies written (≤ maxCount).
    // Safe to call any time after Init; does not step the simulation.
    virtual uint32_t GetDebugBodies(DebugBodyInfo* outBuffer, uint32_t maxCount) = 0;

    // ── Queries (Phase 29) ─────────────────────────────────────────────────
    // Closest hit only. dir doesn't have to be normalised (it is normalised
    // here); a zero dir, maxDistance <= 0 or an empty mask returns false.
    // Only bodies whose layer bit is in mask are hit. hit may be nullptr if
    // you only need yes/no. Both see the world as of the last Step().

    // A ray from `from` along dir, up to maxDistance
    virtual bool RayCast(const vec3& from, const vec3& dir, float maxDistance, LayerMask mask, RayHit* hit) = 0;

    // A sphere of `radius` swept from `from` along dir, up to maxDistance.
    // A sphere that already overlaps something at `from` hits at distance 0.
    virtual bool SphereCast(const vec3& from, const vec3& dir, float maxDistance, float radius, LayerMask mask,
                            RayHit* hit) = 0;

    // ── Characters (Phase 29) ──────────────────────────────────────────────
    // Characters are listed by GetDebugBodies as kinematic capsules.

    // INVALID_CHARACTER on failure (before Init, bad sizes)
    virtual CharacterID CreateCharacter(const CharacterDesc& desc) = 0;

    // Safe with INVALID_CHARACTER or an id that is already gone
    virtual void DestroyCharacter(CharacterID id) = 0;

    // Move with this velocity for deltaTime: collide-and-slide, walk up
    // steps, stick to the floor. Call from the fixed step, not per frame.
    virtual void MoveCharacter(CharacterID id, const vec3& velocity, float deltaTime) = 0;

    // Position, velocity and ground state after the last move
    virtual void GetCharacterState(CharacterID id, CharacterState* out) = 0;

    // Teleport (feet position), zeroing the velocity
    virtual void SetCharacterPosition(CharacterID id, const vec3& position) = 0;
};