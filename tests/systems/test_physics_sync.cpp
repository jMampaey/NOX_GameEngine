#include <doctest/doctest.h>
#include "physics_sync.hpp"
#include "scene_manager.hpp"
#include "module_loader.hpp"

#include <cmath>

// ── PhysicsSync tests (Phase 14, Step 3) ───────────────────────────────────
// Real engine.physics.dll (Jolt) and a real scene: bodies are created from
// RigidBodyComponents, dynamic bodies move their entities, and everything is
// gone again after End.

namespace {

struct PhysicsWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;

    PhysicsWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
    }
    ~PhysicsWorld() {
        if (!physics) return; // the REQUIREs above failed
        physics->Shutdown();
        module.Destroy(physics);
    }

    uint32_t BodyCount() const {
        DebugBodyInfo bodies[64];
        return physics->GetDebugBodies(bodies, 64);
    }

    // The floor + box setup of default.noxscene
    EntityID AddFloor() {
        const EntityID floor = scene.CreateEntity("Floor");
        scene.SetLocalPosition(floor, {0.f, -1.f, 0.f});
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {10.f, 0.5f, 10.f};
        scene.SetRigidBody(floor, &desc);
        return floor;
    }

    EntityID AddBox(const vec3& position) {
        const EntityID box = scene.CreateEntity("Box");
        scene.SetLocalPosition(box, position);
        const RigidBodyDesc desc; // dynamic 1 kg box, half-extent 0.5
        scene.SetRigidBody(box, &desc);
        return box;
    }

    vec3 PositionOf(const EntityID e) {
        vec3 p, r, s;
        scene.GetLocalTransform(e, &p, &r, &s);
        return p;
    }
};

} // namespace

TEST_SUITE("PhysicsSync") {

    TEST_CASE("Begin creates one body per root rigidbody; parented and plain entities are skipped") {
        PhysicsWorld w;
        w.AddFloor();
        const EntityID box = w.AddBox({0.f, 5.f, 0.f});
        const EntityID child = w.scene.CreateEntity("Child");
        w.scene.SetParent(child, box);
        const RigidBodyDesc desc;
        w.scene.SetRigidBody(child, &desc); // parented — skipped (Decision 9)
        w.scene.CreateEntity("NoBody");

        PhysicsSync sync;
        CHECK(sync.Begin(&w.scene, w.physics) == 2);
        CHECK(sync.BodyCount() == 2);
        CHECK(w.BodyCount() == 2);
        CHECK(sync.BodyOf(box) != INVALID_BODY);
        CHECK(sync.BodyOf(child) == INVALID_BODY);
    }

    TEST_CASE("A dynamic box falls onto the static floor and comes to rest; the floor doesn't move") {
        PhysicsWorld w;
        const EntityID floor = w.AddFloor();
        const EntityID box   = w.AddBox({0.f, 5.f, 0.f});

        PhysicsSync sync;
        sync.Begin(&w.scene, w.physics);
        for (int i = 0; i < 300; ++i) sync.Step(1.f / 60.f); // 5 seconds

        // Floor top at -0.5, box half-extent 0.5 → resting centre at y = 0
        const vec3 rest = w.PositionOf(box);
        CHECK(fabsf(rest.y - 0.f) < 0.05f);
        CHECK(fabsf(rest.x) < 0.01f);
        CHECK(fabsf(rest.z) < 0.01f);
        CHECK(w.PositionOf(floor) == vec3{0.f, -1.f, 0.f}); // static entities stay as authored
    }

    TEST_CASE("OnTransformEdited teleports the body; the next Step starts there") {
        PhysicsWorld w;
        w.AddFloor();
        const EntityID box = w.AddBox({0.f, 5.f, 0.f});

        PhysicsSync sync;
        sync.Begin(&w.scene, w.physics);
        for (int i = 0; i < 30; ++i) sync.Step(1.f / 60.f);

        w.scene.SetLocalPosition(box, {5.f, 10.f, -2.f}); // an inspector edit
        sync.OnTransformEdited(box);
        sync.Step(1.f / 600.f); // a tiny step: gravity barely moves it

        const vec3 p = w.PositionOf(box);
        CHECK(fabsf(p.x - 5.f) < 0.01f);
        CHECK(fabsf(p.y - 10.f) < 0.01f);
        CHECK(fabsf(p.z + 2.f) < 0.01f);
    }

    TEST_CASE("End destroys every body; Begin -> End works twice in a row") {
        PhysicsWorld w;
        w.AddFloor();
        w.AddBox({0.f, 5.f, 0.f});

        PhysicsSync sync;
        for (int round = 0; round < 2; ++round) {
            CAPTURE(round);
            CHECK(sync.Begin(&w.scene, w.physics) == 2);
            CHECK(sync.IsActive());
            sync.Step(1.f / 60.f);
            sync.End();
            CHECK_FALSE(sync.IsActive());
            CHECK(sync.BodyCount() == 0);
            CHECK(w.BodyCount() == 0);
        }
    }

    TEST_CASE("Calls without Begin, or with null arguments, are harmless") {
        PhysicsWorld w;
        const EntityID box = w.AddBox({0.f, 5.f, 0.f});

        PhysicsSync sync;
        sync.Step(1.f / 60.f);
        sync.OnTransformEdited(box);
        sync.End();
        CHECK(sync.Begin(nullptr, w.physics) == 0);
        CHECK(sync.Begin(&w.scene, nullptr) == 0);
        CHECK(w.PositionOf(box) == vec3{0.f, 5.f, 0.f});
        CHECK(w.BodyCount() == 0);
    }
}
