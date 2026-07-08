#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <cmath>

// ── Helpers ────────────────────────────────────────────────────────────────

static constexpr float EPSILON = 1e-3f; // coarser than math tests - physics is approximate

static bool Near(float a, float b) { return fabsf(a - b) < EPSILON; }

// ── Fixture ────────────────────────────────────────────────────────────────

struct PhysicsFixture {
    ScopedModule<IPhysics> mod;

    PhysicsFixture() { mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"); }

    bool Valid() const { return mod.Valid(); }

    // Convenience: create and init a physics module with standard gravity
    IPhysics* Make() {
        if (!mod.Valid()) return nullptr;
        IPhysics* p = mod.Create();
        if (p) p->Init({0.f, -9.81f, 0.f});
        return p;
    }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Physics - DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
    }

    TEST_CASE("CreatePhysics returns a non-null pointer") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* p = f.Create();
        CHECK(p != nullptr);
        f.Destroy(p);
    }

    TEST_CASE("Init with standard gravity succeeds") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* p = f.Create();
        REQUIRE(p != nullptr);
        CHECK(p->Init({ 0.f, -9.81f, 0.f }));
        p->Shutdown();
        f.Destroy(p);
    }

    TEST_CASE("Shutdown without Init does not crash") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* p = f.Create();
        REQUIRE(p != nullptr);
        p->Shutdown();
        f.Destroy(p);
    }
}

// ── Body creation ──────────────────────────────────────────────────────────

TEST_SUITE("Physics - body creation") {
    TEST_CASE("CreateBody returns a valid BodyID for a box") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Box;
        desc.half_extents = {0.5f, 0.5f, 0.5f};
        desc.position = {0.f, 0.f, 0.f};

        BodyID id = p->CreateBody(desc);
        CHECK(id != INVALID_BODY);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("CreateBody returns a valid BodyID for a sphere") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;

        BodyID id = p->CreateBody(desc);
        CHECK(id != INVALID_BODY);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("CreateBody returns a valid BodyID for a capsule") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Capsule;
        desc.radius = 0.3f;
        desc.half_height = 0.7f;

        BodyID id = p->CreateBody(desc);
        CHECK(id != INVALID_BODY);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("CreateBody with is_static creates a non-moving body") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Box;
        desc.half_extents = {10.f, 0.5f, 10.f};
        desc.position = {0.f, 0.f, 0.f};
        desc.is_static = true;

        BodyID floor = p->CreateBody(desc);
        REQUIRE(floor != INVALID_BODY);

        // Step many times - static body should not move
        for (int i = 0; i < 60; ++i) p->Step(1.f / 60.f);

        vec3 pos = {};
        p->GetTransform(floor, &pos, nullptr);
        CHECK(Near(pos.x, 0.f));
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("DestroyBody with INVALID_BODY does not crash") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        p->DestroyBody(INVALID_BODY);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("DestroyBody removes the body cleanly") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;

        BodyID id = p->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        p->DestroyBody(id);

        // GetTransform on a destroyed body should be a safe no-op
        vec3 pos = {99.f, 99.f, 99.f};
        p->GetTransform(id, &pos, nullptr);
        CHECK(Near(pos.x, 99.f));

        p->Shutdown();
        f.mod.Destroy(p);
    }
}

// ── Simulation ─────────────────────────────────────────────────────────────

TEST_SUITE("Physics - simulation") {
    TEST_CASE("Dynamic body falls under gravity") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 10.f, 0.f};

        BodyID id = p->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        for (int i = 0; i < 60; ++i) p->Step(1.f / 60.f);

        vec3 pos = {};
        p->GetTransform(id, &pos, nullptr);
        CHECK(pos.y < 9.f);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("SetVelocity moves a dynamic body") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        p->SetGravity({0.f, 0.f, 0.f});

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 0.f, 0.f};

        BodyID id = p->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        p->SetVelocity(id, {10.f, 0.f, 0.f});

        for (int i = 0; i < 60; ++i) p->Step(1.f / 60.f);

        vec3 pos = {};
        p->GetTransform(id, &pos, nullptr);
        CHECK(pos.x > 5.f);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("Dynamic body lands on static floor") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc floor_desc;
        floor_desc.shape = ShapeType::Box;
        floor_desc.half_extents = {50.f, 0.5f, 50.f};
        floor_desc.position = {0.f, -0.5f, 0.f};
        floor_desc.is_static = true;
        p->CreateBody(floor_desc);

        BodyDesc sphere_desc;
        sphere_desc.shape = ShapeType::Sphere;
        sphere_desc.radius = 0.5f;
        sphere_desc.position = {0.f, 5.f, 0.f};
        BodyID sphere = p->CreateBody(sphere_desc);
        REQUIRE(sphere != INVALID_BODY);

        for (int i = 0; i < 180; ++i) p->Step(1.f / 60.f);

        vec3 pos = {};
        p->GetTransform(sphere, &pos, nullptr);
        CHECK(pos.y < 2.f);
        CHECK(pos.y > -1.f);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("SetGravity takes effect on next Step") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        p->SetGravity({0.f, 0.f, 0.f});

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 10.f, 0.f};
        BodyID id = p->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        for (int i = 0; i < 10; ++i) p->Step(1.f / 60.f);

        vec3 pos_before = {};
        p->GetTransform(id, &pos_before, nullptr);
        CHECK(pos_before.y > 9.f);

        p->SetGravity({0.f, -9.81f, 0.f});
        for (int i = 0; i < 60; ++i) p->Step(1.f / 60.f);

        vec3 pos_after = {};
        p->GetTransform(id, &pos_after, nullptr);
        CHECK(pos_after.y < pos_before.y);

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("GetTransform with null pointers does not crash") {
        PhysicsFixture f;
        IPhysics* p = f.Make();
        REQUIRE(p != nullptr);

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        BodyID id = p->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        p->Step(1.f / 60.f);

        p->GetTransform(id, nullptr, nullptr);

        vec3 pos = {};
        p->GetTransform(id, &pos, nullptr);

        vec3 rot = {};
        p->GetTransform(id, nullptr, &rot);

        p->Shutdown();
        f.mod.Destroy(p);
    }
}
