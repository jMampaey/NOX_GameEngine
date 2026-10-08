#include <doctest/doctest.h>
#include "play_session.hpp"
#include "scene_manager.hpp"

#include <vector>

// ── PlaySession (Phase 22, Step 2) ─────────────────────────────────────────
// The simulation part of Play mode on its own, the way game.exe uses it:
// no PlayController, no snapshot, no editor sources. The fixed-step timing
// itself is covered through PlayController in test_play_controller_fixed_step.cpp.

namespace {

struct RecordingPhysics : IPhysics {
    std::vector<float> steps;
    std::vector<vec3>  gravityCalls;
    uint32_t           created   = 0;
    uint32_t           destroyed = 0;

    bool     Init(const vec3&) override { return true; }
    void     Shutdown() override {}
    void     Step(const float dt) override { steps.push_back(dt); }
    BodyID   CreateBody(const BodyDesc&) override { return static_cast<BodyID>(++created); }
    void     DestroyBody(BodyID) override { ++destroyed; }
    void     SetVelocity(BodyID, const vec3&) override {}
    void     GetTransform(BodyID, vec3*, vec3*) override {}
    void     SetTransform(BodyID, const vec3&, const vec3&) override {}
    void     SetGravity(const vec3& gravity) override { gravityCalls.push_back(gravity); }
    uint32_t GetDebugBodies(DebugBodyInfo*, uint32_t) override { return 0; }
    bool     RayCast(const vec3&, const vec3&, float, LayerMask, RayHit*) override { return false; }
    bool     SphereCast(const vec3&, const vec3&, float, float, LayerMask, RayHit*) override { return false; }
    CharacterID CreateCharacter(const CharacterDesc&) override { return INVALID_CHARACTER; }
    void     DestroyCharacter(CharacterID) override {}
    void     MoveCharacter(CharacterID, const vec3&, float) override {}
    void     GetCharacterState(CharacterID, CharacterState*) override {}
    void     SetCharacterPosition(CharacterID, const vec3&) override {}
};

struct RecordingGame : IGameModule {
    int updates = 0;

    bool Init(const GameContext&) override { return true; }
    void Shutdown() override {}
    void Update(float) override { ++updates; }
    void SaveState(StateBlob&) override {}
    void LoadState(const StateBlob&) override {}
};

// A root entity with a static rigidbody, so Begin creates exactly one body
EntityID AddBody(SceneManager& scene) {
    const EntityID entity = scene.CreateEntity("Body");
    RigidBodyDesc  desc;
    desc.motion = MotionType::Static;
    scene.SetRigidBody(entity, &desc);
    return entity;
}

} // namespace

TEST_SUITE("PlaySession") {

    TEST_CASE("Nothing runs before Begin or after End") {
        RecordingPhysics physics;
        RecordingGame    game;
        PlaySession      session;

        session.Tick(1.f / 60.f, &game);
        session.StepOnce(&game);
        CHECK_FALSE(session.IsActive());
        CHECK(physics.steps.empty());
        CHECK(game.updates == 0);

        SceneManager scene;
        session.Begin(&scene, &physics);
        session.End();
        session.Tick(1.f / 60.f, &game);
        CHECK(physics.steps.empty());
        CHECK(game.updates == 0);
    }

    TEST_CASE("Begin creates the bodies and End destroys them") {
        RecordingPhysics physics;
        SceneManager     scene;
        AddBody(scene);
        AddBody(scene);

        PlaySession session;
        CHECK(session.Begin(&scene, &physics) == 2);
        CHECK(session.IsActive());
        CHECK(session.BodyCount() == 2);

        session.End();
        CHECK_FALSE(session.IsActive());
        CHECK(session.BodyCount() == 0);
        CHECK(physics.destroyed == 2);
    }

    TEST_CASE("Begin twice ends the first session") {
        RecordingPhysics physics;
        SceneManager     scene;
        AddBody(scene);

        PlaySession session;
        session.Begin(&scene, &physics);
        session.Begin(&scene, &physics);
        CHECK(physics.created == 2);
        CHECK(physics.destroyed == 1);
        CHECK(session.BodyCount() == 1);
    }

    TEST_CASE("The destructor ends an active session") {
        RecordingPhysics physics;
        SceneManager     scene;
        AddBody(scene);
        {
            PlaySession session;
            session.Begin(&scene, &physics);
        }
        CHECK(physics.destroyed == 1);
    }

    TEST_CASE("Gravity is applied on Begin only once it has been set") {
        RecordingPhysics physics;
        SceneManager     scene;
        PlaySession      session;

        session.Begin(&scene, &physics);
        CHECK(physics.gravityCalls.empty()); // no project settings given: physics keeps its own
        session.End();

        session.SetPhysicsSettings({0.f, -3.f, 0.f}, 60);
        CHECK(physics.gravityCalls.empty()); // not active: nothing to apply it to yet
        session.Begin(&scene, &physics);
        REQUIRE(physics.gravityCalls.size() == 1);
        CHECK(physics.gravityCalls.back().y == -3.f);
    }

    TEST_CASE("Fixed steps and one game update per Tick") {
        RecordingPhysics physics;
        RecordingGame    game;
        SceneManager     scene;
        PlaySession      session;
        session.SetPhysicsSettings({0.f, -9.8f, 0.f}, 120);
        session.Begin(&scene, &physics);

        for (int i = 0; i < 60; ++i) session.Tick(1.f / 60.f, &game);
        CHECK(physics.steps.size() == 120);
        for (const float dt : physics.steps) CHECK(dt == doctest::Approx(1.f / 120.f));
        CHECK(game.updates == 60);
        CHECK(session.FixedStep() == doctest::Approx(1.f / 120.f));
    }

    TEST_CASE("StepOnce is one fixed step and one game update") {
        RecordingPhysics physics;
        RecordingGame    game;
        SceneManager     scene;
        PlaySession      session;
        session.SetPhysicsSettings({0.f, -9.8f, 0.f}, 30);
        session.Begin(&scene, &physics);

        session.StepOnce(&game);
        REQUIRE(physics.steps.size() == 1);
        CHECK(physics.steps.back() == doctest::Approx(1.f / 30.f));
        CHECK(game.updates == 1);
    }

    TEST_CASE("Without physics the game still updates") {
        RecordingGame game;
        SceneManager  scene;
        PlaySession   session;

        CHECK(session.Begin(&scene, nullptr) == 0);
        CHECK(session.IsActive());
        session.Tick(1.f / 60.f, &game);
        CHECK(game.updates == 1);
        session.OnTransformEdited(INVALID_ENTITY); // harmless
    }
}