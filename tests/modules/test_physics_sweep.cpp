#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <cmath>

// ── Swept shapes and impulses (Physics triggers and a first attack, step 1) ─
// Real engine.physics.dll. Zero gravity, so nothing moves while we query.

namespace {

bool Near(const float a, const float b, const float eps = 1e-3f) { return std::fabs(a - b) < eps; }

constexpr LayerMask kWorld     = LayerBit(CollisionLayer::World);
constexpr LayerMask kDynamic   = LayerBit(CollisionLayer::Dynamic);
constexpr LayerMask kCharacter = LayerBit(CollisionLayer::Character);

struct SweepWorld {
    ScopedModule<IPhysics> mod;
    IPhysics*              p = nullptr;

    SweepWorld() {
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        p = mod.Create();
        REQUIRE(p != nullptr);
        REQUIRE(p->Init({0.f, 0.f, 0.f}));
    }
    ~SweepWorld() {
        if (!p) return;
        p->Shutdown();
        mod.Destroy(p);
    }

    BodyID AddStaticBox(const vec3& position, const vec3& halfExtents) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = halfExtents;
        desc.is_static    = true;
        return p->CreateBody(desc);
    }

    BodyID AddDynamicSphere(const vec3& position, const float mass) const {
        BodyDesc desc;
        desc.shape    = ShapeType::Sphere;
        desc.radius   = 0.5f;
        desc.position = position;
        desc.mass     = mass;
        return p->CreateBody(desc);
    }

    // Straight sweep without rotation
    uint32_t Sweep(const QueryShape& shape, const vec3& from, const vec3& to, const LayerMask mask, ShapeHit* out,
                   const uint32_t max) const {
        return p->SweepShape(shape, from, {}, to, {}, mask, out, max);
    }
};

QueryShape Sphere(const float radius) {
    QueryShape s;
    s.shape  = ShapeType::Sphere;
    s.radius = radius;
    return s;
}

QueryShape Box(const vec3& halfExtents) {
    QueryShape s;
    s.shape       = ShapeType::Box;
    s.halfExtents = halfExtents;
    return s;
}

} // namespace

TEST_SUITE("Physics - swept shapes") {
    TEST_CASE("A fast sweep hits a thin wall that an overlap at either end misses") {
        SweepWorld w;
        const BodyID wall = w.AddStaticBox({5.f, 0.f, 0.f}, {0.05f, 1.f, 1.f}); // faces at x = 4.95 and 5.05
        REQUIRE(wall != INVALID_BODY);
        const QueryShape sphere = Sphere(0.2f);

        // The case an overlap test gets wrong: nothing at either end
        CHECK(w.Sweep(sphere, {0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, kWorld, nullptr, 0) == 0);
        CHECK(w.Sweep(sphere, {10.f, 0.f, 0.f}, {10.f, 0.f, 0.f}, kWorld, nullptr, 0) == 0);

        ShapeHit hit;
        REQUIRE(w.Sweep(sphere, {0.f, 0.f, 0.f}, {10.f, 0.f, 0.f}, kWorld, &hit, 1) == 1);
        CHECK(hit.body == wall);
        CHECK(hit.character == INVALID_CHARACTER);
        CHECK(Near(hit.fraction, 0.475f, 0.01f)); // centre at 4.75: a radius before the face
        CHECK(Near(hit.point.x, 4.95f, 0.02f));
        CHECK(Near(hit.normal.x, -1.f, 0.02f));
    }

    TEST_CASE("Every target on the path comes back, sorted by fraction") {
        SweepWorld w;
        const BodyID farBox  = w.AddStaticBox({7.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f});
        const BodyID nearBox = w.AddStaticBox({3.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f});
        REQUIRE(farBox != INVALID_BODY);
        REQUIRE(nearBox != INVALID_BODY);

        ShapeHit hits[4];
        REQUIRE(w.Sweep(Sphere(0.25f), {0.f, 0.f, 0.f}, {10.f, 0.f, 0.f}, kWorld, hits, 4) == 2);
        CHECK(hits[0].body == nearBox);
        CHECK(hits[1].body == farBox);
        CHECK(hits[0].fraction < hits[1].fraction);
    }

    TEST_CASE("A turning blade hits a target on its arc, and misses it when held still") {
        SweepWorld w;
        // Rotating +90 degrees about Y takes the blade from +X to -Z; the
        // target sits on the 45 degree line, clear of the blade at both ends
        const BodyID target = w.AddStaticBox({0.6f, 0.f, -0.6f}, {0.1f, 0.1f, 0.1f});
        REQUIRE(target != INVALID_BODY);
        const QueryShape blade = Box({1.f, 0.05f, 0.05f});

        CHECK(w.p->SweepShape(blade, {}, {0.f, 0.f, 0.f}, {}, {0.f, 0.f, 0.f}, kWorld, nullptr, 0) == 0);
        CHECK(w.p->SweepShape(blade, {}, {0.f, 90.f, 0.f}, {}, {0.f, 90.f, 0.f}, kWorld, nullptr, 0) == 0);

        ShapeHit hit;
        REQUIRE(w.p->SweepShape(blade, {}, {0.f, 0.f, 0.f}, {}, {0.f, 90.f, 0.f}, kWorld, &hit, 1) == 1);
        CHECK(hit.body == target);
        CHECK(hit.fraction > 0.2f);
        CHECK(hit.fraction < 0.8f);
    }

    TEST_CASE("A sweep that starts inside a body hits it at fraction 0") {
        SweepWorld w;
        const BodyID box = w.AddStaticBox({0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        REQUIRE(box != INVALID_BODY);

        ShapeHit hit;
        REQUIRE(w.Sweep(Sphere(0.25f), {0.f, 0.f, 0.f}, {5.f, 0.f, 0.f}, kWorld, &hit, 1) == 1);
        CHECK(hit.body == box);
        CHECK(hit.fraction == 0.f);
    }

    TEST_CASE("A body touched along the whole sweep is reported once, at its first touch") {
        SweepWorld w;
        w.AddStaticBox({0.f, 0.f, 0.f}, {5.f, 5.f, 5.f});

        ShapeHit hits[4];
        CHECK(w.p->SweepShape(Box({0.5f, 0.1f, 0.1f}), {-2.f, 0.f, 0.f}, {}, {2.f, 0.f, 0.f}, {0.f, 120.f, 0.f},
                              kWorld, hits, 4) == 1);
        CHECK(hits[0].fraction == 0.f);
    }

    TEST_CASE("The mask filters layers, and characters come back as characters") {
        SweepWorld w;
        w.AddStaticBox({5.f, 1.f, 3.f}, {0.5f, 0.5f, 0.5f}); // off the path: never hit
        CharacterDesc desc;
        desc.position = {5.f, 0.f, 0.f};
        const CharacterID c = w.p->CreateCharacter(desc);
        REQUIRE(c != INVALID_CHARACTER);

        const QueryShape sphere = Sphere(0.2f);
        CHECK(w.Sweep(sphere, {0.f, 1.f, 0.f}, {10.f, 1.f, 0.f}, kWorld | kDynamic, nullptr, 0) == 0);

        ShapeHit hit;
        REQUIRE(w.Sweep(sphere, {0.f, 1.f, 0.f}, {10.f, 1.f, 0.f}, kCharacter, &hit, 1) == 1);
        CHECK(hit.character == c);
        CHECK(hit.body == INVALID_BODY);
    }

    TEST_CASE("maxHits keeps the earliest hits, a null buffer counts them all") {
        SweepWorld w;
        const BodyID first = w.AddStaticBox({2.f, 0.f, 0.f}, {0.25f, 0.25f, 0.25f});
        const BodyID second = w.AddStaticBox({4.f, 0.f, 0.f}, {0.25f, 0.25f, 0.25f});
        w.AddStaticBox({6.f, 0.f, 0.f}, {0.25f, 0.25f, 0.25f});
        const QueryShape sphere = Sphere(0.2f);

        CHECK(w.Sweep(sphere, {}, {10.f, 0.f, 0.f}, kWorld, nullptr, 0) == 3);

        ShapeHit hits[2];
        REQUIRE(w.Sweep(sphere, {}, {10.f, 0.f, 0.f}, kWorld, hits, 2) == 2);
        CHECK(hits[0].body == first);
        CHECK(hits[1].body == second);
    }

    TEST_CASE("Invalid sweeps return 0 without crashing") {
        SweepWorld w;
        w.AddStaticBox({}, {1.f, 1.f, 1.f});
        const vec3 from = {}, to = {1.f, 0.f, 0.f};

        CHECK(w.Sweep(Sphere(0.5f), from, to, 0, nullptr, 0) == 0);                    // empty mask
        CHECK(w.Sweep(Sphere(0.f), from, to, kWorld, nullptr, 0) == 0);                // no radius
        CHECK(w.Sweep(Box({1.f, 0.f, 1.f}), from, to, kWorld, nullptr, 0) == 0);       // flat box
        CHECK(w.Sweep(Sphere(0.5f), {NAN, 0.f, 0.f}, to, kWorld, nullptr, 0) == 0);    // NaN pose

        ShapeHit hit;
        hit.fraction = 0.5f;
        CHECK(w.Sweep(Sphere(0.5f), from, to, kWorld, &hit, 0) == 0); // no room: nothing written
        CHECK(hit.fraction == 0.5f);
    }

    TEST_CASE("SweepShape before Init returns 0") {
        ScopedModule<IPhysics> mod;
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* p = mod.Create();
        REQUIRE(p != nullptr);
        CHECK(p->SweepShape(Sphere(0.5f), {}, {}, {1.f, 0.f, 0.f}, {}, LAYER_MASK_ALL, nullptr, 0) == 0);
        mod.Destroy(p);
    }
}

TEST_SUITE("Physics - impulses") {
    TEST_CASE("AddImpulse changes a dynamic body's velocity by impulse / mass") {
        SweepWorld w;
        const BodyID ball = w.AddDynamicSphere({}, 2.f);
        REQUIRE(ball != INVALID_BODY);

        w.p->AddImpulse(ball, {4.f, 0.f, 0.f}); // 2 m/s
        for (int i = 0; i < 60; ++i) w.p->Step(1.f / 60.f);

        // 2 m/s for a second, minus Jolt's default linear damping (0.05/s):
        // the body slows by ~2.5% on average over the second, so ~1.95 m
        vec3 position;
        w.p->GetTransform(ball, &position, nullptr);
        CAPTURE(position.x);
        CHECK(position.x > 1.9f);
        CHECK(position.x < 2.01f);
        CHECK(Near(position.y, 0.f, 0.01f));
    }

    TEST_CASE("AddImpulse ignores static bodies and unknown IDs") {
        SweepWorld w;
        const BodyID wall = w.AddStaticBox({}, {1.f, 1.f, 1.f});
        w.p->AddImpulse(wall, {1000.f, 0.f, 0.f});
        w.p->AddImpulse(INVALID_BODY, {1.f, 0.f, 0.f});
        w.p->AddImpulse(12345, {1.f, 0.f, 0.f});
        for (int i = 0; i < 10; ++i) w.p->Step(1.f / 60.f);

        vec3 position = {9.f, 9.f, 9.f};
        w.p->GetTransform(wall, &position, nullptr);
        CHECK(position == vec3{});
    }
}