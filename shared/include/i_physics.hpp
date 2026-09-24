#pragma once

#include "i_module.hpp"
#include "types.hpp"

// ── BodyID ─────────────────────────────────────────────────────────────────
using BodyID = uint32_t;
constexpr auto INVALID_BODY = UINT32_MAX;

// ── ShapeType ──────────────────────────────────────────────────────────────
enum class ShapeType : uint32_t {
    Box,
    Sphere,
    Capsule
};

// ── MotionType ─────────────────────────────────────────────────────────────
// How a body participates in the simulation. Reported back through
// DebugBodyInfo so the editor can tell body types apart.
//   Static    — never moves
//   Dynamic   — driven by forces, gravity and collisions
//   Kinematic — moved only by SetVelocity / SetTransform, pushes dynamic
//               bodies but is not pushed back
enum class MotionType : uint32_t {
    Static,
    Dynamic,
    Kinematic
};

// ── BodyDesc ───────────────────────────────────────────────────────────────
// POD descriptor passed to CreateBody. Safe to cross the DLL boundary.
// Fill only the fields relevant to your chosen shape:
//   Box     — half_extents
//   Sphere  — radius
//   Capsule — radius, half_height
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
};