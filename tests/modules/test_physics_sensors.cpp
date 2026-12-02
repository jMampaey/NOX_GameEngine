#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <vector>

// ── Sensors (Physics triggers and a first attack, step 4) ───────────────────
// Real engine.physics.dll: BodyDesc::is_sensor bodies report what overlaps
// them through DrainContacts and push nothing.

namespace {

constexpr float kStep = 1.f / 60.f;

struct SensorWorld {
    ScopedModule<IPhysics>    mod;
    IPhysics*                 p = nullptr;
    std::vector<ContactEvent> events;

    SensorWorld() {
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        p = mod.Create();
        REQUIRE(p != nullptr);
        REQUIRE(p->Init({0.f, -9.81f, 0.f}));
    }
    ~SensorWorld() {
        if (!p) return;
        p->Shutdown();
        mod.Destroy(p);
    }

    BodyID AddFloor() const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = {0.f, -0.5f, 0.f};
        desc.half_extents = {10.f, 0.5f, 10.f};
        desc.is_static    = true;
        return p->CreateBody(desc);
    }

    BodyID AddSensor(const vec3& position, const vec3& halfExtents) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = halfExtents;
        desc.is_sensor    = true;
        desc.layer        = CollisionLayer::Dynamic; // ignored: sensors are always on Trigger
        desc.mass         = 50.f;                    // ignored too
        return p->CreateBody(desc);
    }

    BodyID AddBox(const vec3& position) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = {0.25f, 0.25f, 0.25f};
        return p->CreateBody(desc);
    }

    void Run(const float seconds) {
        const int steps = static_cast<int>(seconds / kStep + 0.5f);
        for (int i = 0; i < steps; ++i) {
            p->Step(kStep);
            Drain();
        }
    }

    void Drain() {
        ContactEvent buffer[16];
        uint32_t     count;
        do {
            count = p->DrainContacts(buffer, 16);
            events.insert(events.end(), buffer, buffer + count);
        } while (count == 16);
    }

    // Events between the sensor and a body, with the sensor flag on the sensor's side
    int Count(const ContactKind kind, const BodyID sensor, const BodyID body) const {
        int n = 0;
        for (const ContactEvent& e : events) {
            if (e.kind != kind) continue;
            if ((e.bodyA == sensor && e.sensorA && !e.sensorB && e.bodyB == body) ||
                (e.bodyB == sensor && e.sensorB && !e.sensorA && e.bodyA == body))
                ++n;
        }
        return n;
    }

    float Height(const BodyID body) const {
        vec3 position;
        p->GetTransform(body, &position, nullptr);
        return position.y;
    }
};

} // namespace

TEST_SUITE("Physics - sensors") {
    TEST_CASE("A box falls through a sensor: it enters, leaves, and is never slowed") {
        SensorWorld w;
        const BodyID floor  = w.AddFloor();
        const BodyID sensor = w.AddSensor({0.f, 3.f, 0.f}, {2.f, 0.5f, 2.f});
        const BodyID box    = w.AddBox({0.f, 6.f, 0.f});
        REQUIRE(sensor != INVALID_BODY);

        w.Run(3.f);
        CHECK(w.Count(ContactKind::Begin, sensor, box) == 1);
        CHECK(w.Count(ContactKind::End, sensor, box) == 1);
        CHECK(w.Height(box) < 0.5f); // went straight through to the floor
        CHECK(w.Height(sensor) == doctest::Approx(3.f)); // static: never moves

        // The floor isn't touched by the sensor (Trigger and World don't collide)
        for (const ContactEvent& e : w.events)
            CHECK_FALSE(((e.bodyA == sensor && e.bodyB == floor) || (e.bodyA == floor && e.bodyB == sensor)));
    }

    TEST_CASE("A box coming to rest inside a sensor stays inside while it sleeps") {
        SensorWorld w;
        w.AddFloor();
        const BodyID sensor = w.AddSensor({0.f, 0.5f, 0.f}, {2.f, 1.f, 2.f}); // around the floor's surface
        const BodyID box    = w.AddBox({0.f, 1.f, 0.f});
        w.Run(4.f); // lands inside, falls asleep

        CHECK(w.Count(ContactKind::Begin, sensor, box) == 1);
        CHECK(w.Count(ContactKind::End, sensor, box) == 0);

        w.p->SetTransform(box, {5.f, 0.25f, 0.f}, {}); // out, and awake again
        w.Run(0.2f);
        CHECK(w.Count(ContactKind::End, sensor, box) == 1);
    }

    TEST_CASE("A character walking through a sensor enters and leaves it, unblocked") {
        SensorWorld w;
        w.AddFloor();
        const BodyID sensor = w.AddSensor({2.f, 1.f, 0.f}, {0.5f, 1.f, 2.f});
        CharacterDesc desc;
        desc.position = {0.f, 0.f, 0.f};
        const CharacterID c = w.p->CreateCharacter(desc);
        REQUIRE(c != INVALID_CHARACTER);

        for (int i = 0; i < 150; ++i) {
            w.p->MoveCharacter(c, {2.f, 0.f, 0.f}, kStep);
            w.p->Step(kStep);
            w.Drain();
        }
        int enters = 0, exits = 0;
        for (const ContactEvent& e : w.events) {
            const bool match = (e.bodyA == sensor && e.sensorA && e.characterB == c) ||
                               (e.bodyB == sensor && e.sensorB && e.characterA == c);
            if (!match) continue;
            if (e.kind == ContactKind::Begin) ++enters;
            else ++exits;
        }
        CHECK(enters == 1);
        CHECK(exits == 1);

        CharacterState state;
        w.p->GetCharacterState(c, &state);
        CHECK(state.position.x > 4.f); // walked right through it
    }

    TEST_CASE("Clearing Trigger and Dynamic in the matrix hides boxes from sensors") {
        SensorWorld w;
        CollisionMatrix m = CollisionMatrix::Default();
        m.Set(CollisionLayer::Trigger, CollisionLayer::Dynamic, false);
        w.p->SetCollisionMatrix(m);
        w.AddFloor();
        const BodyID sensor = w.AddSensor({0.f, 3.f, 0.f}, {2.f, 0.5f, 2.f});
        const BodyID box    = w.AddBox({0.f, 6.f, 0.f});
        w.Run(2.f);
        CHECK(w.Count(ContactKind::Begin, sensor, box) == 0);
    }

    TEST_CASE("Sensors are marked in the debug bodies, solid bodies aren't") {
        SensorWorld w;
        w.AddFloor();
        w.AddSensor({0.f, 3.f, 0.f}, {1.f, 1.f, 1.f});
        DebugBodyInfo bodies[4];
        REQUIRE(w.p->GetDebugBodies(bodies, 4) == 2);
        CHECK(bodies[0].sensor != bodies[1].sensor); // exactly one of the two
        const DebugBodyInfo& sensor = bodies[0].sensor ? bodies[0] : bodies[1];
        CHECK(sensor.motionType == MotionType::Static);
    }
}