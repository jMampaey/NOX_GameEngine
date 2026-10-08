#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <cmath>

// ── Helpers ────────────────────────────────────────────────────────────────

static constexpr auto EPSILON = 1e-3f; // coarser than math tests - physics is approximate

static bool Near(const float a, const float b) { return fabsf(a - b) < EPSILON; }
static bool Near(const float a, const float b, const float eps) { return fabsf(a - b) < eps; }

// ── Fixture ────────────────────────────────────────────────────────────────

struct PhysicsFixture {
    ScopedModule<IPhysics> mod;

    PhysicsFixture() { mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"); }

    // Convenience: create and init a physics module with standard gravity
    [[nodiscard]] IPhysics* Make() const {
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
        for (auto i = 0; i < 60; ++i) p->Step(1.f / 60.f);

        vec3 pos = {};
        p->GetTransform(floor, &pos, nullptr);
        CHECK(Near(pos.x, 0.f));
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));

        p->Shutdown();
        f.mod.Destroy(p);
    }

    TEST_CASE("DestroyBody with INVALID_BODY does not crash") {
        const PhysicsFixture f;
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

        for (auto i = 0; i < 60; ++i) p->Step(1.f / 60.f);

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

        for (auto i = 0; i < 60; ++i) p->Step(1.f / 60.f);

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

        for (auto i = 0; i < 180; ++i) p->Step(1.f / 60.f);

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

        for (auto i = 0; i < 10; ++i) p->Step(1.f / 60.f);

        vec3 pos_before = {};
        p->GetTransform(id, &pos_before, nullptr);
        CHECK(pos_before.y > 9.f);

        p->SetGravity({0.f, -9.81f, 0.f});
        for (auto i = 0; i < 60; ++i) p->Step(1.f / 60.f);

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

// ── Queries (Phase 29, Step 1) ─────────────────────────────────────────────
// A static floor whose top is at y = 0, and helpers for a wall and a box.

namespace {

struct QueryWorld {
    PhysicsFixture f;
    IPhysics*      p = nullptr;

    QueryWorld() {
        p = f.Make();
        REQUIRE(p != nullptr);
        p->SetGravity({0.f, 0.f, 0.f}); // nothing should move while we query
    }
    ~QueryWorld() {
        if (!p) return;
        p->Shutdown();
        f.mod.Destroy(p);
    }

    BodyID AddStaticBox(const vec3& position, const vec3& halfExtents) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = halfExtents;
        desc.is_static    = true;
        return p->CreateBody(desc);
    }

    BodyID AddFloor() const { return AddStaticBox({0.f, -0.5f, 0.f}, {10.f, 0.5f, 10.f}); }

    BodyID AddDynamicBox(const vec3& position, const CollisionLayer layer = CollisionLayer::Auto) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = {0.5f, 0.5f, 0.5f};
        desc.layer        = layer;
        return p->CreateBody(desc);
    }
};

constexpr LayerMask kWorld   = LayerBit(CollisionLayer::World);
constexpr LayerMask kDynamic = LayerBit(CollisionLayer::Dynamic);

} // namespace

TEST_SUITE("Physics - queries") {
    TEST_CASE("RayCast down hits the floor at the right point, normal and distance") {
        QueryWorld w;
        const BodyID floor = w.AddFloor();
        REQUIRE(floor != INVALID_BODY);

        RayHit hit;
        REQUIRE(w.p->RayCast({1.f, 5.f, 2.f}, {0.f, -1.f, 0.f}, 10.f, kWorld, &hit));
        CHECK(hit.body == floor);
        CHECK(Near(hit.distance, 5.f));
        CHECK(Near(hit.point.x, 1.f));
        CHECK(Near(hit.point.y, 0.f));
        CHECK(Near(hit.point.z, 2.f));
        CHECK(Near(hit.normal.x, 0.f));
        CHECK(Near(hit.normal.y, 1.f));
        CHECK(Near(hit.normal.z, 0.f));
    }

    TEST_CASE("RayCast normalises dir: a long dir gives the same hit") {
        QueryWorld w;
        w.AddFloor();

        RayHit hit;
        REQUIRE(w.p->RayCast({0.f, 3.f, 0.f}, {0.f, -7.f, 0.f}, 10.f, kWorld, &hit));
        CHECK(Near(hit.distance, 3.f));
    }

    TEST_CASE("RayCast misses: pointing away, or too short") {
        QueryWorld w;
        w.AddFloor();

        RayHit hit;
        CHECK_FALSE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, 1.f, 0.f}, 100.f, LAYER_MASK_ALL, &hit));
        CHECK_FALSE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 4.f, LAYER_MASK_ALL, &hit));
    }

    TEST_CASE("RayCast with a mask without World ignores the floor") {
        QueryWorld w;
        w.AddFloor();

        CHECK_FALSE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, kDynamic, nullptr));
        CHECK(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, kWorld | kDynamic, nullptr));
    }

    TEST_CASE("A box on the Dynamic layer is hit only when the mask includes Dynamic") {
        QueryWorld w;
        const BodyID box = w.AddDynamicBox({0.f, 1.f, -5.f}); // Auto -> Dynamic
        REQUIRE(box != INVALID_BODY);
        w.p->Step(1.f / 60.f);

        CHECK_FALSE(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, kWorld, nullptr));

        RayHit hit;
        REQUIRE(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, kDynamic, &hit));
        CHECK(hit.body == box);
        CHECK(Near(hit.distance, 4.5f));
        CHECK(Near(hit.normal.z, 1.f));
    }

    TEST_CASE("A moving body asked to be on World is put on Dynamic instead") {
        QueryWorld w;
        const BodyID box = w.AddDynamicBox({0.f, 1.f, -5.f}, CollisionLayer::World);
        REQUIRE(box != INVALID_BODY);

        CHECK_FALSE(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, kWorld, nullptr));
        CHECK(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, kDynamic, nullptr));
    }

    TEST_CASE("An explicit layer is kept: a dynamic box on Enemy") {
        QueryWorld w;
        const BodyID box = w.AddDynamicBox({0.f, 1.f, -5.f}, CollisionLayer::Enemy);
        REQUIRE(box != INVALID_BODY);

        CHECK_FALSE(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, kDynamic, nullptr));
        CHECK(w.p->RayCast({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 20.f, LayerBit(CollisionLayer::Enemy), nullptr));
    }

    TEST_CASE("SphereCast stops a radius short of a wall") {
        QueryWorld w;
        const BodyID wall = w.AddStaticBox({5.f, 1.f, 0.f}, {0.5f, 5.f, 5.f}); // near face at x = 4.5
        REQUIRE(wall != INVALID_BODY);

        RayHit hit;
        REQUIRE(w.p->SphereCast({0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, 20.f, 0.5f, kWorld, &hit));
        CHECK(hit.body == wall);
        CHECK(Near(hit.distance, 4.f, 0.02f));
        CHECK(Near(hit.point.x, 4.5f, 0.02f));
        CHECK(Near(hit.normal.x, -1.f, 0.02f));
        CHECK(Near(hit.normal.y, 0.f, 0.02f));
    }

    TEST_CASE("SphereCast misses past maxDistance and respects the mask") {
        QueryWorld w;
        w.AddStaticBox({5.f, 1.f, 0.f}, {0.5f, 5.f, 5.f});

        CHECK_FALSE(w.p->SphereCast({0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, 3.5f, 0.5f, kWorld, nullptr));
        CHECK_FALSE(w.p->SphereCast({0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, 20.f, 0.5f, kDynamic, nullptr));
    }

    TEST_CASE("SphereCast starting inside a wall hits at distance 0") {
        QueryWorld w;
        w.AddStaticBox({0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});

        RayHit hit;
        REQUIRE(w.p->SphereCast({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, 5.f, 0.25f, kWorld, &hit));
        CHECK(Near(hit.distance, 0.f));
    }

    TEST_CASE("Invalid query arguments return false without crashing") {
        QueryWorld w;
        w.AddFloor();
        const vec3 from = {0.f, 5.f, 0.f};
        const vec3 down = {0.f, -1.f, 0.f};

        CHECK_FALSE(w.p->RayCast(from, {0.f, 0.f, 0.f}, 10.f, LAYER_MASK_ALL, nullptr)); // zero dir
        CHECK_FALSE(w.p->RayCast(from, down, 0.f, LAYER_MASK_ALL, nullptr));             // no length
        CHECK_FALSE(w.p->RayCast(from, down, 10.f, 0, nullptr));                         // empty mask
        CHECK_FALSE(w.p->SphereCast(from, down, 10.f, 0.f, LAYER_MASK_ALL, nullptr));    // no radius
        CHECK_FALSE(w.p->SphereCast(from, {0.f, 0.f, 0.f}, 10.f, 0.5f, LAYER_MASK_ALL, nullptr));
    }

    TEST_CASE("Queries before Init return false") {
        PhysicsFixture f;
        REQUIRE(f.mod.Valid());
        IPhysics* p = f.mod.Create();
        REQUIRE(p != nullptr);

        CHECK_FALSE(p->RayCast({}, {0.f, -1.f, 0.f}, 10.f, LAYER_MASK_ALL, nullptr));
        CHECK_FALSE(p->SphereCast({}, {0.f, -1.f, 0.f}, 10.f, 0.5f, LAYER_MASK_ALL, nullptr));

        f.mod.Destroy(p);
    }

    TEST_CASE("A destroyed body is no longer hit") {
        QueryWorld w;
        const BodyID floor = w.AddFloor();
        w.p->DestroyBody(floor);

        CHECK_FALSE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, LAYER_MASK_ALL, nullptr));
    }
}