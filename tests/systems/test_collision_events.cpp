#include <doctest/doctest.h>
#include "physics_events.hpp"
#include "physics_sync.hpp"
#include "scene_manager.hpp"
#include "module_loader.hpp"

#include <vector>

// ── Collision events through PhysicsSync (Physics triggers and a first attack, step 3) ─
// Real engine.physics.dll, a real scene and an EventBus: contacts come out as
// entities, on the main thread, inside Step.

namespace {

constexpr float kStep = 1.f / 60.f;

struct Recorder {
    std::vector<CollisionEvent> begins;
    std::vector<CollisionEvent> ends;

    static void OnBegin(const void* data, void* user) {
        static_cast<Recorder*>(user)->begins.push_back(*static_cast<const CollisionEvent*>(data));
    }
    static void OnEnd(const void* data, void* user) {
        static_cast<Recorder*>(user)->ends.push_back(*static_cast<const CollisionEvent*>(data));
    }
};

struct EventWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    EventBus               bus;
    Recorder               recorder;
    PhysicsSync            sync;

    EventWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
        bus.Subscribe(EVENT_COLLISION_BEGIN, &Recorder::OnBegin, &recorder);
        bus.Subscribe(EVENT_COLLISION_END, &Recorder::OnEnd, &recorder);
        sync.SetEventBus(&bus);
    }
    ~EventWorld() {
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

    void Run(const float seconds) {
        const int steps = static_cast<int>(seconds / kStep + 0.5f);
        for (int i = 0; i < steps; ++i) sync.Step(kStep);
    }
};

} // namespace

TEST_SUITE("PhysicsSync - collision events") {
    TEST_CASE("A box landing on the floor publishes one Begin naming both entities") {
        EventWorld w;
        const EntityID floor = w.AddFloor();
        const EntityID box   = w.AddBox({0.f, 2.f, 0.f});
        REQUIRE(w.sync.Begin(&w.scene, w.physics) == 2);

        w.Run(2.f);
        REQUIRE(w.recorder.begins.size() == 1);
        const CollisionEvent& hit = w.recorder.begins.front();
        CHECK(hit.Involves(box));
        CHECK(hit.Other(box) == floor);
        CHECK(hit.Other(floor) == box);
        CHECK(hit.Other(12345) == INVALID_ENTITY);
        CHECK(w.recorder.ends.empty());
    }

    TEST_CASE("A subscriber sees this step's positions: the box is already on the floor") {
        EventWorld w;
        w.AddFloor();
        const EntityID box = w.AddBox({0.f, 2.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);

        struct Probe {
            SceneManager* scene;
            EntityID      box;
            float         y = 99.f;
            static void On(const void*, void* user) {
                auto* probe = static_cast<Probe*>(user);
                vec3 p, r, s;
                probe->scene->GetLocalTransform(probe->box, &p, &r, &s);
                probe->y = p.y;
            }
        } probe{&w.scene, box};
        w.bus.Subscribe(EVENT_COLLISION_BEGIN, &Probe::On, &probe);

        w.Run(2.f);
        CHECK(probe.y < 0.7f); // not still up at 2 m where the step started
    }

    TEST_CASE("Moving the entity away ends the collision") {
        EventWorld w;
        const EntityID floor = w.AddFloor();
        const EntityID box   = w.AddBox({0.f, 0.6f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Run(0.5f);
        REQUIRE(w.recorder.begins.size() == 1);

        w.scene.SetLocalPosition(box, {0.f, 5.f, 0.f});
        w.sync.OnTransformEdited(box);
        w.Run(0.1f);
        REQUIRE(w.recorder.ends.size() == 1);
        CHECK(w.recorder.ends.front().Involves(floor));
        CHECK(w.recorder.ends.front().normal == vec3{});
    }

    TEST_CASE("Ending the session publishes nothing, and the next session starts clean") {
        EventWorld w;
        w.AddFloor();
        w.AddBox({0.f, 0.6f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Run(0.5f);
        REQUIRE(w.recorder.begins.size() == 1);

        w.sync.End();
        CHECK(w.recorder.ends.empty());
        CHECK(w.physics->DrainContacts(nullptr, 0) == 0);

        w.sync.Begin(&w.scene, w.physics); // the box starts on the floor again
        w.Run(0.5f);
        CHECK(w.recorder.begins.size() == 2);
        CHECK(w.recorder.ends.empty());
    }

    TEST_CASE("Without a bus, contacts are dropped instead of piling up") {
        EventWorld w;
        w.sync.SetEventBus(nullptr);
        w.AddFloor();
        w.AddBox({0.f, 0.6f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Run(0.5f);
        CHECK(w.recorder.begins.empty());
        CHECK(w.physics->DrainContacts(nullptr, 0) == 0);
    }
}