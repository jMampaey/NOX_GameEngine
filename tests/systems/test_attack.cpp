#include <doctest/doctest.h>
#include "attack_logic.hpp"
#include "health.hpp"
#include "physics_sync.hpp"
#include "scene_manager.hpp"
#include "module_loader.hpp"
#include "component_registry.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

// ── game.Attack (Physics triggers and a first attack, step 5) ───────────────
// AttackLogic with the real engine.physics.dll, a real scene and PhysicsSync
// (which puts each entity's ID in its body's user data). Gravity is off so
// targets stay where they are put.

namespace {

constexpr float kFrame = 1.f / 60.f;

struct AttackWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    ComponentRegistry      registry;
    PhysicsSync            sync;
    EntityID               attacker = INVALID_ENTITY;

    AttackWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, 0.f, 0.f}));

        // game.Attack and game.Health are in this executable's component list
        // (attack_logic.cpp includes them); the scene needs them registered
        RegisterAllComponents(registry, ComponentOwner::Game);
        scene.SetComponentRegistry(&registry);

        attacker = scene.CreateEntity("Attacker");
        REQUIRE(scene.Add<Attack>(attacker) != nullptr);
    }
    ~AttackWorld() {
        sync.End();
        if (!physics) return;
        physics->Shutdown();
        module.Destroy(physics);
    }

    Attack& Attacker() { return *scene.Get<Attack>(attacker); }

    // A 1 kg box (dynamic by default), with game.Health
    EntityID AddTarget(const char* name, const vec3& position, const vec3& halfExtents = {0.25f, 0.25f, 0.25f},
                       const MotionType motion = MotionType::Dynamic) {
        const EntityID e = scene.CreateEntity(name);
        scene.SetLocalPosition(e, position);
        RigidBodyDesc desc;
        desc.motion      = motion;
        desc.halfExtents = halfExtents;
        scene.SetRigidBody(e, &desc);
        REQUIRE(scene.Add<Health>(e) != nullptr);
        return e;
    }

    void Start() { REQUIRE(sync.Begin(&scene, physics) > 0); sync.Step(kFrame); }

    // One frame of the window: the blade at position, no rotation
    std::vector<AttackLogic::Hit> Swing(const vec3& position, const vec3& rotation = {}) {
        // A whole swing's worth, as GameModule::UpdateAttacks passes: a smaller
        // buffer would hide targets past its size from these tests
        AttackLogic::Hit hits[Attack::kMaxHits];
        const uint32_t   n = AttackLogic::Sweep(Attacker(), *physics, scene, attacker, position, rotation, kFrame,
                                                hits, Attack::kMaxHits);
        return {hits, hits + n};
    }

    float HealthOf(const EntityID e) { return scene.Get<Health>(e)->current; }
};

bool Contains(const std::vector<AttackLogic::Hit>& hits, const EntityID e) {
    return std::any_of(hits.begin(), hits.end(), [e](const AttackLogic::Hit& h) { return h.entity == e; });
}

} // namespace

TEST_SUITE("Attack - hit window") {
    TEST_CASE("HitStart opens the window, HitEnd closes it after one more sweep") {
        Attack a;
        CHECK_FALSE(a.active);
        AttackLogic::OnNotify(a, AttackLogic::kHitEnd); // nothing to end
        CHECK_FALSE(a.ending);

        AttackLogic::OnNotify(a, AttackLogic::kHitStart);
        CHECK(a.active);
        CHECK_FALSE(a.hasPrevious);
        AttackLogic::OnNotify(a, NoxNotifyHash("Hit")); // other notifies change nothing
        CHECK(a.active);

        AttackLogic::OnNotify(a, AttackLogic::kHitEnd);
        CHECK(a.active);
        CHECK(a.ending);
    }

    TEST_CASE("Nothing is swept while the window is closed, and HitEnd's sweep is the last") {
        AttackWorld w;
        const EntityID box = w.AddTarget("Box", {0.f, 0.f, 0.f});
        w.Start();

        CHECK(w.Swing({0.f, 0.f, 0.f}).empty()); // closed: the box overlaps but isn't hit
        CHECK(w.HealthOf(box) == 100.f);

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitEnd);
        CHECK(Contains(w.Swing({0.f, 0.f, 0.f}), box)); // the closing sweep still hits
        CHECK_FALSE(w.Attacker().active);
    }

    TEST_CASE("A window whose HitEnd never comes closes by itself") {
        AttackWorld w;
        w.AddTarget("Box", {10.f, 0.f, 0.f});
        w.Start();
        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        for (int i = 0; i < 200 && w.Attacker().active; ++i) w.Swing({0.f, 0.f, 0.f});
        CHECK_FALSE(w.Attacker().active);
    }
}

TEST_SUITE("Attack - sweeps") {
    TEST_CASE("Each target is hit once per swing, and again in the next swing") {
        AttackWorld w;
        const EntityID box = w.AddTarget("Box", {0.f, 0.f, 0.f});
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        CHECK(Contains(w.Swing({0.f, 0.f, 0.f}), box));
        CHECK(w.Swing({0.f, 0.f, 0.f}).empty()); // still overlapping: no second hit
        CHECK(w.Swing({0.1f, 0.f, 0.f}).empty());

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart); // next swing
        CHECK(Contains(w.Swing({0.f, 0.f, 0.f}), box));
    }

    TEST_CASE("A fast swing hits a thin target it passes in one frame") {
        AttackWorld w;
        const EntityID plank = w.AddTarget("Plank", {0.f, 0.f, 0.f}, {0.02f, 1.f, 1.f});
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        CHECK(w.Swing({-3.f, 0.f, 0.f}).empty()); // first pose: far away
        CHECK(Contains(w.Swing({3.f, 0.f, 0.f}), plank)); // 6 m in one frame, straight through
    }

    TEST_CASE("The attacker and its parents are never hit") {
        AttackWorld w;
        const EntityID player = w.AddTarget("Player", {0.f, 0.f, 0.f});
        w.scene.SetParent(w.attacker, player);
        const EntityID box = w.AddTarget("Box", {0.3f, 0.f, 0.f});
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        const auto hits = w.Swing({0.f, 0.f, 0.f}, {0.f, 0.f, 90.f}); // a long blade across both
        CHECK_FALSE(Contains(hits, player));
        CHECK(Contains(hits, box));
    }

    TEST_CASE("Only the chosen layers are hit") {
        AttackWorld w;
        const EntityID box = w.AddTarget("Box", {0.f, 0.f, 0.f});
        w.Attacker().hitDynamic = false;
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        CHECK(w.Swing({0.f, 0.f, 0.f}).empty());
        CHECK(w.HealthOf(box) == 100.f);
        CHECK(AttackLogic::MaskOf(w.Attacker()) == LayerBit(CollisionLayer::Enemy));
    }

    TEST_CASE("One sweep hits every target it touches, more than 8 included") {
        AttackWorld w;
        std::vector<EntityID> targets;
        for (int i = 0; i < 12; ++i) // a 4 x 3 grid of small boxes, all inside the hitbox
            targets.push_back(w.AddTarget("Box",
                                          {-1.2f + 0.8f * static_cast<float>(i % 4), 0.f,
                                           -0.8f + 0.8f * static_cast<float>(i / 4)},
                                          {0.1f, 0.1f, 0.1f}));
        w.Attacker().hitboxHalfExtents = {2.f, 2.f, 2.f};
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        const auto hits = w.Swing({0.f, 0.f, 0.f});
        CHECK(hits.size() == 12);
        for (const EntityID t : targets) CHECK(Contains(hits, t));
    }

    TEST_CASE("A swing stops at kMaxHits targets") {
        AttackWorld w;
        for (int i = 0; i < 20; ++i) // a 5 x 4 grid
            w.AddTarget("Box",
                        {-1.6f + 0.8f * static_cast<float>(i % 5), 0.f, -1.2f + 0.8f * static_cast<float>(i / 5)},
                        {0.1f, 0.1f, 0.1f});
        w.Attacker().hitboxHalfExtents = {2.f, 2.f, 2.f};
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        CHECK(w.Swing({0.f, 0.f, 0.f}).size() == Attack::kMaxHits);
        CHECK(w.Attacker().hitCount == Attack::kMaxHits);
        CHECK(w.Swing({0.f, 0.f, 0.f}).empty()); // the list is full: the rest of this swing hits nothing
    }
}

TEST_SUITE("Attack - hits") {
    TEST_CASE("A hit takes damage from game.Health, never below zero, and not from the invulnerable") {
        AttackWorld w;
        const EntityID box   = w.AddTarget("Box", {0.f, 0.f, 0.f});
        const EntityID tough = w.AddTarget("Tough", {0.f, 0.f, 2.f});
        w.scene.Get<Health>(tough)->invulnerable = true;
        w.Start();

        Attack& a = w.Attacker();
        a.damage  = 30.f;
        AttackLogic::Apply(w.scene, *w.physics, a, {-2.f, 0.f, 0.f}, {box, w.sync.BodyOf(box), {}});
        CHECK(w.HealthOf(box) == doctest::Approx(70.f));
        a.damage = 500.f;
        AttackLogic::Apply(w.scene, *w.physics, a, {-2.f, 0.f, 0.f}, {box, w.sync.BodyOf(box), {}});
        CHECK(w.HealthOf(box) == 0.f);
        AttackLogic::Apply(w.scene, *w.physics, a, {-2.f, 0.f, 0.f}, {tough, w.sync.BodyOf(tough), {}});
        CHECK(w.HealthOf(tough) == 100.f);
    }

    TEST_CASE("A dynamic body is knocked away from the attacker and up, a static one stays") {
        AttackWorld w;
        const EntityID box  = w.AddTarget("Box", {0.f, 0.f, 0.f});
        const EntityID wall = w.AddTarget("Wall", {0.f, 0.f, 5.f}, {1.f, 1.f, 0.2f}, MotionType::Static);
        w.Start();

        Attack& a     = w.Attacker();
        a.knockback   = 4.f;
        a.knockbackUp = 1.f;
        AttackLogic::Apply(w.scene, *w.physics, a, {-2.f, 3.f, 0.f}, {box, w.sync.BodyOf(box), {}});
        AttackLogic::Apply(w.scene, *w.physics, a, {-2.f, 0.f, 5.f}, {wall, w.sync.BodyOf(wall), {}});
        for (int i = 0; i < 30; ++i) w.sync.Step(kFrame);

        vec3 p, r, s;
        w.scene.GetLocalTransform(box, &p, &r, &s);
        CHECK(p.x > 0.5f);                      // away from the attacker (who is at -x)
        CHECK(p.y > 0.1f);                      // and up (the attacker's height doesn't tilt it)
        CHECK(std::fabs(p.z) < 0.05f);
        w.scene.GetLocalTransform(wall, &p, &r, &s);
        CHECK(p.x == doctest::Approx(0.f));
    }

    TEST_CASE("The whole loop: open, swing through two props, each hit once with damage and a push") {
        AttackWorld w;
        const EntityID a = w.AddTarget("A", {1.f, 0.f, 0.f});
        const EntityID b = w.AddTarget("B", {2.f, 0.f, 0.f});
        w.Start();

        AttackLogic::OnNotify(w.Attacker(), AttackLogic::kHitStart);
        std::vector<AttackLogic::Hit> all;
        for (int i = 0; i <= 10; ++i) {
            const auto hits = w.Swing({0.3f * static_cast<float>(i), 0.f, 0.f});
            all.insert(all.end(), hits.begin(), hits.end());
            for (const auto& hit : hits) AttackLogic::Apply(w.scene, *w.physics, w.Attacker(), {-1.f, 0.f, 0.f}, hit);
        }
        CHECK(std::count_if(all.begin(), all.end(), [a](const auto& h) { return h.entity == a; }) == 1);
        CHECK(std::count_if(all.begin(), all.end(), [b](const auto& h) { return h.entity == b; }) == 1);
        CHECK(w.HealthOf(a) == doctest::Approx(75.f));
        CHECK(w.HealthOf(b) == doctest::Approx(75.f));
    }
}