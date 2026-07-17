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
    // No-op on static bodies
    virtual void SetVelocity(BodyID id, const vec3& velocity) = 0;

    // Teleport a body to a new world-space position and rotation (Euler degrees).
    // Also zeroes linear and angular velocity so the body doesn't carry momentum
    // from its previous position. No-op on static bodies or INVALID_BODY.
    virtual void SetTransform(BodyID id, const vec3& position, const vec3& rotation) = 0;

    // Read back the world-space position and rotation (Euler degrees)
    // after the most recent Step(). outPosition and outRotation may
    // each be nullptr if you only need one of them
    virtual void GetTransform(BodyID id, vec3* outPosition, vec3* outRotation) = 0;

    // Change gravity at runtime - takes effect on the next Step()
    virtual void SetGravity(const vec3& gravity) = 0;
};