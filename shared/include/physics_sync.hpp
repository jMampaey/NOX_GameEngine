#pragma once

#include "i_physics.hpp"
#include "i_scene.hpp"

#include <vector>

// ── PhysicsSync ────────────────────────────────────────────────────────────
//
// Connects scene entities with RigidBodyComponents to physics bodies while
// the scene is being simulated (Play mode):
//
//   Begin(scene, physics) — one body per ROOT entity with a rigidbody, created
//                           at the entity's position and rotation. Parented
//                           rigidbodies are skipped with a warning (Decision 9:
//                           bodies live in world space, the scene stores local
//                           transforms). Collider sizes come from the component,
//                           not from the entity's scale.
//   Step(dt)              — steps the simulation, then writes every DYNAMIC
//                           body's transform back into its entity. Static and
//                           kinematic entities are left as they are.
//   OnTransformEdited(e)  — the inspector moved an entity: teleport its body
//                           there (and zero its velocity). This replaces the old
//                           float-comparison edit detection in GameModule — the
//                           inspector KNOWS when it made an edit.
//   End()                 — destroys every body it created.
//
// Bodies only exist between Begin and End; the scene itself never stores a
// BodyID (Decision 1). Main thread only.
//
// Part of engine.systems.objects (editor + tests only).

class PhysicsSync {
public:
    PhysicsSync() = default;
    ~PhysicsSync() { End(); }

    PhysicsSync(const PhysicsSync&)            = delete;
    PhysicsSync& operator=(const PhysicsSync&) = delete;

    // Creates the bodies. Calls End() first if a previous Begin is still active.
    // Returns the number of bodies created.
    uint32_t Begin(IScene* scene, IPhysics* physics);

    void Step(float deltaTime);
    void OnTransformEdited(EntityID entity);
    void End();

    [[nodiscard]] bool     IsActive() const { return m_physics != nullptr; }
    [[nodiscard]] uint32_t BodyCount() const { return static_cast<uint32_t>(m_bodies.size()); }

    // The body created for an entity, or INVALID_BODY
    [[nodiscard]] BodyID BodyOf(EntityID entity) const;

private:
    struct Binding {
        EntityID   entity;
        BodyID     body;
        MotionType motion;
    };

    IScene*              m_scene   = nullptr;
    IPhysics*            m_physics = nullptr;
    std::vector<Binding> m_bodies;
};
