#include <doctest/doctest.h>
#include "physics_sync.hpp"
#include "play_session.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "module_loader.hpp"

#include <algorithm>
#include <cmath>
#include <string>

// ── Characters in PhysicsSync (Phase 29, Step 3) ───────────────────────────
// CharacterMotion on its own (the gravity / jump rules, no physics), then
// nox.CharacterController through PhysicsSync with the real engine.physics.dll
// and a real scene, and the component's runtime fields in scene files.

namespace {

constexpr float kStep = 1.f / 60.f;

CharacterState StateWith(const GroundState ground, const vec3& velocity = {}) {
    CharacterState state;
    state.ground   = ground;
    state.velocity = velocity;
    return state;
}

struct CharacterWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    PhysicsSync            sync;

    CharacterWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
        sync.SetGravity({0.f, -9.81f, 0.f});
    }
    ~CharacterWorld() {
        if (!physics) return; // the REQUIREs above failed
        sync.End();
        physics->Shutdown();
        module.Destroy(physics);
    }

    // Static floor, top at y = 0
    EntityID AddFloor() {
        const EntityID floor = scene.CreateEntity("Floor");
        scene.SetLocalPosition(floor, {0.f, -0.5f, 0.f});
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {20.f, 0.5f, 20.f};
        scene.SetRigidBody(floor, &desc);
        return floor;
    }

    EntityID AddPlayer(const vec3& feet) {
        const EntityID player = scene.CreateEntity("Player");
        scene.SetLocalPosition(player, feet);
        REQUIRE(scene.Add<CharacterControllerComponent>(player) != nullptr);
        return player;
    }

    CharacterControllerComponent& Controller(const EntityID e) {
        CharacterControllerComponent* controller = scene.Get<CharacterControllerComponent>(e);
        REQUIRE(controller != nullptr);
        return *controller;
    }

    vec3 PositionOf(const EntityID e) {
        vec3 p, r, s;
        scene.GetLocalTransform(e, &p, &r, &s);
        return p;
    }

    void Steps(const int count) {
        for (int i = 0; i < count; ++i) sync.Step(kStep);
    }

    uint32_t DebugBodyCount() const {
        DebugBodyInfo bodies[64];
        return physics->GetDebugBodies(bodies, 64);
    }
};

} // namespace

TEST_SUITE("CharacterMotion") {

    TEST_CASE("On the ground: no vertical speed, horizontal from moveVelocity, its y ignored") {
        CharacterControllerDesc controller;
        controller.moveVelocity = {2.f, 5.f, -1.f};
        const vec3 v = CharacterMotion::StepVelocity(controller, StateWith(GroundState::OnGround, {0.f, -3.f, 0.f}),
                                                     {0.f, -10.f, 0.f}, 0.1f);
        CHECK(v.x == 2.f);
        CHECK(v.y == 0.f);
        CHECK(v.z == -1.f);
    }

    TEST_CASE("In the air, gravity x gravityScale accumulates") {
        CharacterControllerDesc controller;
        const vec3 gravity = {0.f, -10.f, 0.f};
        CHECK(CharacterMotion::StepVelocity(controller, StateWith(GroundState::InAir, {0.f, -2.f, 0.f}), gravity, 0.1f)
                  .y == doctest::Approx(-3.f));

        controller.gravityScale = 2.f;
        CHECK(CharacterMotion::StepVelocity(controller, StateWith(GroundState::InAir, {0.f, -2.f, 0.f}), gravity, 0.1f)
                  .y == doctest::Approx(-4.f));

        controller.gravityScale = 0.f; // floats
        CHECK(CharacterMotion::StepVelocity(controller, StateWith(GroundState::InAir, {0.f, -2.f, 0.f}), gravity, 0.1f)
                  .y == doctest::Approx(-2.f));
    }

    TEST_CASE("Steep ground counts as air: the character slides off") {
        CharacterControllerDesc controller;
        CHECK_FALSE(CharacterMotion::IsGrounded(StateWith(GroundState::OnSteepGround)));
        CHECK(CharacterMotion::StepVelocity(controller, StateWith(GroundState::OnSteepGround), {0.f, -10.f, 0.f}, 0.1f)
                  .y == doctest::Approx(-1.f));
    }

    TEST_CASE("A jump on the ground sets the vertical speed and is used up") {
        CharacterControllerDesc controller;
        controller.jumpSpeed = 7.f;
        const vec3 v = CharacterMotion::StepVelocity(controller, StateWith(GroundState::OnGround), {0.f, -10.f, 0.f}, 0.1f);
        CHECK(v.y == 7.f); // no gravity on the take-off step
        CHECK(controller.jumpSpeed == 0.f);
    }

    TEST_CASE("A jump in the air is dropped, not kept for later") {
        CharacterControllerDesc controller;
        controller.jumpSpeed = 7.f;
        const vec3 v = CharacterMotion::StepVelocity(controller, StateWith(GroundState::InAir, {0.f, -1.f, 0.f}),
                                                     {0.f, -10.f, 0.f}, 0.1f);
        CHECK(v.y == doctest::Approx(-2.f));
        CHECK(controller.jumpSpeed == 0.f);
    }

    TEST_CASE("Touching the ground while rising counts as air (the step after a jump)") {
        const CharacterState rising = StateWith(GroundState::OnGround, {0.f, 6.f, 0.f});
        CHECK_FALSE(CharacterMotion::IsGrounded(rising));
        CharacterControllerDesc controller;
        CHECK(CharacterMotion::StepVelocity(controller, rising, {0.f, -10.f, 0.f}, 0.1f).y == doctest::Approx(5.f));
        CHECK(CharacterMotion::IsGrounded(StateWith(GroundState::OnGround, {0.f, 0.05f, 0.f})));
    }
}

TEST_SUITE("PhysicsSync - characters") {

    TEST_CASE("Begin creates one character per root controller and skips parented ones are skipped") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 0.f, 0.f});
        const EntityID child  = w.AddPlayer({2.f, 0.f, 0.f});
        w.scene.SetParent(child, player); // parented: skipped with a warning

        CHECK(w.sync.Begin(&w.scene, w.physics) == 1); // the floor body
        CHECK(w.sync.CharacterCount() == 1);
        CHECK(w.sync.CharacterOf(player) != INVALID_CHARACTER);
        CHECK(w.sync.CharacterOf(child) == INVALID_CHARACTER);
        CHECK(w.DebugBodyCount() == 2); // floor + character capsule
    }

    TEST_CASE("Rigidbody and controller on one entity: only the character is created") {
        CharacterWorld w;
        const EntityID both = w.AddPlayer({0.f, 0.f, 0.f});
        const RigidBodyDesc body;
        w.scene.SetRigidBody(both, &body);

        CHECK(w.sync.Begin(&w.scene, w.physics) == 0);
        CHECK(w.sync.CharacterCount() == 1);
        CHECK(w.sync.BodyOf(both) == INVALID_BODY);
    }

    TEST_CASE("Falls onto the floor, lands and reports grounded") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 2.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);

        w.Steps(10);
        CHECK_FALSE(w.Controller(player).grounded);
        CHECK(w.Controller(player).velocity.y < -1.f); // falling

        w.Steps(110); // 2 s in total
        CHECK(w.Controller(player).grounded);
        CHECK(fabsf(w.Controller(player).velocity.y) < 0.01f);
        CHECK(fabsf(w.PositionOf(player).y) < 0.05f); // feet on the floor top
    }

    TEST_CASE("moveVelocity walks it and the entity follows") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 0.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Steps(10); // settle

        w.Controller(player).moveVelocity = {3.f, 0.f, 0.f};
        w.Steps(60);
        const vec3 p = w.PositionOf(player);
        CHECK(p.x == doctest::Approx(3.f).epsilon(0.05));
        CHECK(fabsf(p.z) < 0.01f);
        CHECK(w.Controller(player).velocity.x == doctest::Approx(3.f).epsilon(0.05));
    }

    TEST_CASE("A jump reaches v^2 / 2g, is used up once, and lands again") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 0.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Steps(10);
        REQUIRE(w.Controller(player).grounded);

        w.Controller(player).jumpSpeed = 5.f;
        w.Steps(1);
        CHECK(w.Controller(player).jumpSpeed == 0.f); // used up by that step
        CHECK_FALSE(w.Controller(player).grounded);

        float peak = 0.f;
        for (int i = 0; i < 120; ++i) {
            w.Steps(1);
            peak = (std::max)(peak, w.PositionOf(player).y);
        }
        const float expected = 5.f * 5.f / (2.f * 9.81f); // 1.27 m
        CHECK(peak == doctest::Approx(expected).epsilon(0.08));
        CHECK(w.Controller(player).grounded); // landed within the 2 s
        CHECK(fabsf(w.PositionOf(player).y) < 0.05f);

        w.Steps(60); // no second jump without a new jumpSpeed
        CHECK(fabsf(w.PositionOf(player).y) < 0.05f);
    }

    TEST_CASE("gravityScale 0: walks off a ledge and floats") {
        CharacterWorld w;
        const EntityID player = w.AddPlayer({0.f, 5.f, 0.f}); // no floor at all
        w.Controller(player).gravityScale = 0.f;
        w.sync.Begin(&w.scene, w.physics);
        w.Steps(60);
        CHECK(w.PositionOf(player).y == doctest::Approx(5.f).epsilon(0.001));
    }

    TEST_CASE("Gravity comes from SetGravity, not the physics world") {
        CharacterWorld w;
        const EntityID player = w.AddPlayer({0.f, 10.f, 0.f});
        w.sync.SetGravity({0.f, -2.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Steps(60); // 1 s: falls ~1 m at 2 m/s^2, ~4.9 m at 9.81
        CHECK(w.PositionOf(player).y == doctest::Approx(9.f).epsilon(0.02));
    }

    TEST_CASE("OnTransformEdited teleports the character and resets its runtime state") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 0.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Controller(player).moveVelocity = {3.f, 0.f, 0.f};
        w.Steps(30);

        w.scene.SetLocalPosition(player, {-5.f, 0.f, 4.f}); // an inspector edit
        w.sync.OnTransformEdited(player);
        CHECK(w.Controller(player).velocity == vec3{});

        w.Controller(player).moveVelocity = {};
        w.Steps(1);
        const vec3 p = w.PositionOf(player);
        CHECK(p.x == doctest::Approx(-5.f).epsilon(0.01));
        CHECK(p.z == doctest::Approx(4.f).epsilon(0.01));
    }

    TEST_CASE("Removing the component while playing leaves the character standing still") {
        CharacterWorld w;
        w.AddFloor();
        const EntityID player = w.AddPlayer({0.f, 0.f, 0.f});
        w.sync.Begin(&w.scene, w.physics);
        w.Steps(10);
        const vec3 before = w.PositionOf(player);

        CHECK(w.scene.Remove<CharacterControllerComponent>(player));
        w.Steps(30); // no crash, no movement
        const vec3 after = w.PositionOf(player);
        CHECK(fabsf(after.x - before.x) < 0.01f);
        CHECK(fabsf(after.y - before.y) < 0.01f);
    }

    TEST_CASE("End destroys every character and Begin then End works twice in a row") {
        CharacterWorld w;
        w.AddFloor();
        w.AddPlayer({0.f, 0.f, 0.f});
        w.AddPlayer({3.f, 0.f, 0.f});

        for (int round = 0; round < 2; ++round) {
            CAPTURE(round);
            w.sync.Begin(&w.scene, w.physics);
            CHECK(w.sync.CharacterCount() == 2);
            CHECK(w.DebugBodyCount() == 3);
            w.Steps(5);
            w.sync.End();
            CHECK(w.sync.CharacterCount() == 0);
            CHECK(w.DebugBodyCount() == 0);
        }
    }
}

TEST_SUITE("PlaySession - characters") {

    TEST_CASE("Project gravity reaches the characters") {
        CharacterWorld w;
        const EntityID player = w.AddPlayer({0.f, 10.f, 0.f});

        PlaySession session;
        session.SetPhysicsSettings({0.f, -2.f, 0.f}, 60);
        session.Begin(&w.scene, w.physics);
        CHECK(session.CharacterCount() == 1);
        for (int i = 0; i < 60; ++i) session.Tick(kStep, nullptr);
        CHECK(w.PositionOf(player).y == doctest::Approx(9.f).epsilon(0.02));
        session.End();
        CHECK(w.DebugBodyCount() == 0);
    }
}

TEST_SUITE("nox.CharacterController - scene files") {

    TEST_CASE("Runtime fields are not saved, authored ones are, and load back") {
        SceneManager      scene;
        ComponentRegistry registry;
        scene.Init();
        scene.RegisterComponents(registry);
        scene.SetComponentRegistry(&registry);

        const EntityID player = scene.CreateEntity("Player");
        CharacterControllerComponent* controller = scene.Add<CharacterControllerComponent>(player);
        REQUIRE(controller != nullptr);
        controller->height       = 2.2f;
        controller->moveVelocity = {1.f, 2.f, 3.f};
        controller->jumpSpeed    = 4.f;
        controller->velocity     = {5.f, 6.f, 7.f};
        controller->grounded     = true;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
        CHECK(text.find("nox.CharacterController") != std::string::npos);
        CHECK(text.find("\"height\": 2.2") != std::string::npos);
        CHECK(text.find("moveVelocity") == std::string::npos);
        CHECK(text.find("jumpSpeed") == std::string::npos);
        CHECK(text.find("\"velocity\"") == std::string::npos);
        CHECK(text.find("grounded") == std::string::npos);

        const SceneResult loaded = SceneSerializer::LoadFromString(text.data(), text.size(), &scene);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        const EntityID again = scene.FindEntityByName("Player");
        const CharacterControllerComponent* back = scene.Get<CharacterControllerComponent>(again);
        REQUIRE(back != nullptr);
        CHECK(back->height == 2.2f);
        CHECK(back->moveVelocity == vec3{}); // defaults: every Play starts at rest
        CHECK(back->jumpSpeed == 0.f);
        CHECK_FALSE(back->grounded);
    }
}