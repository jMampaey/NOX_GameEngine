#include <doctest/doctest.h>
#include "physics_events.hpp"
#include "physics_sync.hpp"
#include "scene_manager.hpp"
#include "module_loader.hpp"

#include <vector>

// ── nox.Trigger through PhysicsSync (Physics triggers and a first attack, step 4) ─
// Real engine.physics.dll, a real scene and an EventBus.

namespace {

constexpr float kStep = 1.f / 60.f;

struct Recorder {
    std::vector<TriggerEvent>   enters;
    std::vector<TriggerEvent>   exits;
    std::vector<CollisionEvent> collisions;

    static void OnEnter(const void* data, void* user) {
        static_cast<Recorder*>(user)->enters.push_back(*static_cast<const TriggerEvent*>(data));
    }
    static void OnExit(const void* data, void* user) {
        static_cast<Recorder*>(user)->exits.push_back(*static_cast<const TriggerEvent*>(data));
    }
    static void OnCollision(const void* data, void* user) {
        static_cast<Recorder*>(user)->collisions.push_back(*static_cast<const CollisionEvent*>(data));
    }
};

struct TriggerWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    EventBus               bus;
    Recorder               recorder;
    PhysicsSync            sync;

    TriggerWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
        bus.Subscribe(EVENT_TRIGGER_ENTER, &Recorder::OnEnter, &recorder);
        bus.Subscribe(EVENT_TRIGGER_EXIT, &Recorder::OnExit, &recorder);
        bus.Subscribe(EVENT_COLLISION_BEGIN, &Recorder::OnCollision, &recorder);
        sync.SetEventBus(&bus);
        sync.SetGravity({0.f, -9.81f, 0.f});
    }
    ~TriggerWorld() {
        sync.End();
        if (!physics) return;
        physics->Shutdown();
        module.Destroy(physics);
    }

    EntityID AddFloor() {
        const EntityID floor = scene.CreateEntity("Floor");
        scene.SetLocalPosition(floor, {0.f, -0.5f, 0.f});
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {20.f, 0.5f, 20.f};
        scene.SetRigidBody(floor, &desc);
        return floor;
    }

    EntityID AddTrigger(const vec3& position, const vec3& halfExtents) {
        const EntityID e = scene.CreateEntity("Zone");
        scene.SetLocalPosition(e, position);
        TriggerComponent* trigger = scene.Add<TriggerComponent>(e);
        REQUIRE(trigger != nullptr);
        trigger->halfExtents = halfExtents;
        return e;
    }

    EntityID AddBox(const vec3& position) {
        const EntityID box = scene.CreateEntity("Box");
        scene.SetLocalPosition(box, position);
        RigidBodyDesc desc;
        desc.halfExtents = {0.25f, 0.25f, 0.25f};
        scene.SetRigidBody(box, &desc);
        return box;
    }

    TriggerComponent& Trigger(const EntityID e) {
        TriggerComponent* trigger = scene.Get<TriggerComponent>(e);
        REQUIRE(trigger != nullptr);
        return *trigger;
    }

    void Run(const float seconds) {
        const int steps = static_cast<int>(seconds / kStep + 0.5f);
        for (int i = 0; i < steps; ++i) sync.Step(kStep);
    }
};

} // namespace

TEST_SUITE("PhysicsSync - triggers") {
    TEST_CASE("A box falling through a trigger enters and exits it, and collides with nothing there") {
        TriggerWorld w;
        const EntityID floor = w.AddFloor();
        const EntityID zone  = w.AddTrigger({0.f, 3.f, 0.f}, {2.f, 0.5f, 2.f});
        const EntityID box   = w.AddBox({0.f, 6.f, 0.f});
        REQUIRE(w.sync.Begin(&w.scene, w.physics) == 3); // floor, sensor, box

        w.Run(3.f);
        REQUIRE(w.recorder.enters.size() == 1);
        REQUIRE(w.recorder.exits.size() == 1);
        CHECK(w.recorder.enters.front().trigger == zone);
        CHECK(w.recorder.enters.front().other == box);
        CHECK(w.recorder.exits.front().trigger == zone);
        CHECK(w.recorder.exits.front().other == box);

        // Only the landing is a collision; the trigger never is
        REQUIRE(w.recorder.collisions.size() == 1);
        CHECK(w.recorder.collisions.front().Involves(floor));
        CHECK_FALSE(w.recorder.collisions.front().Involves(zone));
    }

    TEST_CASE("A trigger that doesn't report Dynamic ignores the box - read when it happens") {
        TriggerWorld w;
        w.AddFloor();
        const EntityID zone = w.AddTrigger({0.f, 3.f, 0.f}, {2.f, 0.5f, 2.f});
        w.Trigger(zone).reportDynamic = false;
        w.AddBox({0.f, 6.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);

        w.Run(3.f);
        CHECK(w.recorder.enters.empty());
        CHECK(w.recorder.exits.empty());
    }

    TEST_CASE("A character walking through a trigger enters and leaves it") {
        TriggerWorld w;
        w.AddFloor();
        const EntityID zone   = w.AddTrigger({2.f, 1.f, 0.f}, {0.5f, 1.f, 2.f});
        const EntityID player = w.scene.CreateEntity("Player");
        REQUIRE(w.scene.Add<CharacterControllerComponent>(player) != nullptr);
        w.sync.Begin(&w.scene, w.physics);

        for (int i = 0; i < 150; ++i) {
            w.scene.Get<CharacterControllerComponent>(player)->moveVelocity = {2.f, 0.f, 0.f};
            w.sync.Step(kStep);
        }
        REQUIRE(w.recorder.enters.size() == 1);
        CHECK(w.recorder.enters.front().trigger == zone);
        CHECK(w.recorder.enters.front().other == player);
        CHECK(w.recorder.exits.size() == 1);
    }

    TEST_CASE("A trigger that doesn't report characters ignores the player") {
        TriggerWorld w;
        w.AddFloor();
        const EntityID zone = w.AddTrigger({2.f, 1.f, 0.f}, {0.5f, 1.f, 2.f});
        w.Trigger(zone).reportCharacters = false;
        const EntityID player = w.scene.CreateEntity("Player");
        REQUIRE(w.scene.Add<CharacterControllerComponent>(player) != nullptr);
        w.sync.Begin(&w.scene, w.physics);
        for (int i = 0; i < 150; ++i) {
            w.scene.Get<CharacterControllerComponent>(player)->moveVelocity = {2.f, 0.f, 0.f};
            w.sync.Step(kStep);
        }
        CHECK(w.recorder.enters.empty());
    }

    TEST_CASE("A trigger on an entity that is also a rigidbody, or on a child, is skipped") {
        TriggerWorld w;
        const EntityID both = w.AddBox({0.f, 5.f, 0.f});
        REQUIRE(w.scene.Add<TriggerComponent>(both) != nullptr);

        const EntityID parent = w.scene.CreateEntity("Parent");
        const EntityID child  = w.AddTrigger({0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        w.scene.SetParent(child, parent);

        CHECK(w.sync.Begin(&w.scene, w.physics) == 1); // only the box's rigidbody
        DebugBodyInfo bodies[4];
        REQUIRE(w.physics->GetDebugBodies(bodies, 4) == 1);
        CHECK_FALSE(bodies[0].sensor);
    }
}