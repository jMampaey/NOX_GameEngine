#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <cmath>
#include <vector>

// ── Contact events (Physics triggers and a first attack, step 3) ────────────
// Real engine.physics.dll: Jolt's contact callbacks, counted per pair and
// drained on the main thread.

namespace {

constexpr float kStep = 1.f / 60.f;

struct ContactWorld {
    ScopedModule<IPhysics>    mod;
    IPhysics*                 p = nullptr;
    std::vector<ContactEvent> events; // everything drained so far

    ContactWorld() {
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        p = mod.Create();
        REQUIRE(p != nullptr);
        REQUIRE(p->Init({0.f, -9.81f, 0.f}));
    }
    ~ContactWorld() {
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

    BodyID AddBox(const vec3& position) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = {0.5f, 0.5f, 0.5f};
        return p->CreateBody(desc);
    }

    // Steps and drains after every step, like PhysicsSync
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

    int Count(const ContactKind kind, const BodyID a, const BodyID b) const {
        int n = 0;
        for (const ContactEvent& e : events)
            if (e.kind == kind && ((e.bodyA == a && e.bodyB == b) || (e.bodyA == b && e.bodyB == a))) ++n;
        return n;
    }
};

} // namespace

TEST_SUITE("Physics - contacts") {
    TEST_CASE("A box landing on the floor begins once, however long it lies there") {
        ContactWorld w;
        const BodyID floor = w.AddFloor();
        const BodyID box   = w.AddBox({0.f, 2.f, 0.f});
        w.Run(3.f); // lands, settles, falls asleep (Jolt drops sleeping contacts: no End for that)

        CHECK(w.Count(ContactKind::Begin, box, floor) == 1);
        CHECK(w.Count(ContactKind::End, box, floor) == 0);

        // The Begin carries where and which way
        for (const ContactEvent& e : w.events) {
            if (e.kind != ContactKind::Begin) continue;
            CHECK(e.characterA == INVALID_CHARACTER);
            CHECK(e.characterB == INVALID_CHARACTER);
            CHECK(e.point.y == doctest::Approx(0.f).epsilon(0.05));
            CHECK(std::fabs(e.normal.y) == doctest::Approx(1.f).epsilon(0.05)); // sign depends on which side is A
        }
    }

    TEST_CASE("Lifting the box off the floor ends the contact, dropping it again begins a new one") {
        ContactWorld w;
        const BodyID floor = w.AddFloor();
        const BodyID box   = w.AddBox({0.f, 0.6f, 0.f});
        SUBCASE("while awake") { w.Run(0.3f); }
        SUBCASE("after it fell asleep") { w.Run(3.f); }
        REQUIRE(w.Count(ContactKind::Begin, box, floor) == 1);
        REQUIRE(w.Count(ContactKind::End, box, floor) == 0);

        w.p->SetTransform(box, {0.f, 5.f, 0.f}, {});
        w.Run(0.1f);
        CHECK(w.Count(ContactKind::End, box, floor) == 1);

        w.Run(2.f);
        CHECK(w.Count(ContactKind::Begin, box, floor) == 2);
    }

    TEST_CASE("A sleeping box woken by another landing on it keeps its floor contact") {
        ContactWorld w;
        const BodyID floor  = w.AddFloor();
        const BodyID bottom = w.AddBox({0.f, 0.5f, 0.f});
        w.Run(3.f); // asleep
        const BodyID top = w.AddBox({0.f, 3.f, 0.f});
        w.Run(2.f);

        CHECK(w.Count(ContactKind::Begin, bottom, floor) == 1);
        CHECK(w.Count(ContactKind::End, bottom, floor) == 0);
        CHECK(w.Count(ContactKind::Begin, top, bottom) == 1);
    }

    TEST_CASE("Two boxes hitting each other mid-air report their pair") {
        ContactWorld w;
        w.p->SetGravity({0.f, 0.f, 0.f});
        const BodyID left  = w.AddBox({-2.f, 0.f, 0.f});
        const BodyID right = w.AddBox({2.f, 0.f, 0.f});
        w.p->SetVelocity(left, {4.f, 0.f, 0.f});
        w.p->SetVelocity(right, {-4.f, 0.f, 0.f});
        w.Run(1.f);
        CHECK(w.Count(ContactKind::Begin, left, right) == 1);
    }

    TEST_CASE("A pair that doesn't collide reports nothing") {
        ContactWorld w;
        CollisionMatrix m = CollisionMatrix::Default();
        m.Set(CollisionLayer::World, CollisionLayer::Dynamic, false);
        w.p->SetCollisionMatrix(m);
        const BodyID floor = w.AddFloor();
        const BodyID box   = w.AddBox({0.f, 1.f, 0.f});
        w.Run(1.f);
        CHECK(w.Count(ContactKind::Begin, box, floor) == 0);
    }

    TEST_CASE("A character walking into a dynamic box reports it as a character") {
        ContactWorld w;
        w.AddFloor();
        const BodyID box = w.AddBox({1.5f, 0.5f, 0.f});
        CharacterDesc desc;
        desc.position = {0.f, 0.f, 0.f};
        const CharacterID c = w.p->CreateCharacter(desc);
        REQUIRE(c != INVALID_CHARACTER);

        for (int i = 0; i < 60; ++i) {
            w.p->MoveCharacter(c, {2.f, 0.f, 0.f}, kStep);
            w.p->Step(kStep);
            w.Drain();
        }
        bool found = false;
        for (const ContactEvent& e : w.events) {
            if (e.kind != ContactKind::Begin) continue;
            if ((e.characterA == c && e.bodyB == box) || (e.characterB == c && e.bodyA == box)) found = true;
        }
        CHECK(found);
    }

    TEST_CASE("A destroyed body leaves no End and nothing queued behind") {
        ContactWorld w;
        const BodyID floor = w.AddFloor();
        const BodyID box   = w.AddBox({0.f, 0.6f, 0.f});
        w.Run(0.5f);
        REQUIRE(w.Count(ContactKind::Begin, box, floor) == 1);

        w.p->DestroyBody(box);
        w.Run(0.5f);
        CHECK(w.Count(ContactKind::End, box, floor) == 0);
        CHECK(w.p->DrainContacts(nullptr, 0) == 0);
    }

    TEST_CASE("A null buffer counts without draining, a small buffer drains in order") {
        ContactWorld w;
        const BodyID floor = w.AddFloor();
        w.AddBox({-3.f, 0.5f, 0.f}); // resting on the floor from the start
        w.AddBox({0.f, 0.5f, 0.f});
        w.AddBox({3.f, 0.5f, 0.f});
        for (int i = 0; i < 30; ++i) w.p->Step(kStep); // not drained
        (void)floor;

        const uint32_t queued = w.p->DrainContacts(nullptr, 0);
        CHECK(queued == 3);
        CHECK(w.p->DrainContacts(nullptr, 0) == queued); // counting took nothing

        ContactEvent one[1];
        CHECK(w.p->DrainContacts(one, 1) == 1);
        CHECK(w.p->DrainContacts(nullptr, 0) == queued - 1);
        ContactEvent rest[8];
        CHECK(w.p->DrainContacts(rest, 8) == queued - 1);
        CHECK(w.p->DrainContacts(rest, 8) == 0);
    }

    TEST_CASE("Before Init and after Shutdown there is nothing to drain") {
        ScopedModule<IPhysics> mod;
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* p = mod.Create();
        REQUIRE(p != nullptr);
        ContactEvent buffer[4];
        CHECK(p->DrainContacts(buffer, 4) == 0);
        mod.Destroy(p);
    }
}