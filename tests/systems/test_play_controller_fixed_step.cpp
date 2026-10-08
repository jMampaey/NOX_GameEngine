#include <doctest/doctest.h>
#include "play_controller.hpp"
#include "scene_manager.hpp"

#include <vector>

// ── PlayController fixed physics steps (Phase 21, Step 6) ──────────────────
// A fake IPhysics that only records its calls: how many steps a frame runs,
// at which length, and when gravity reaches the physics world.

namespace {

struct CountingPhysics : IPhysics {
    std::vector<float> steps;
    std::vector<vec3>  gravityCalls;

    bool     Init(const vec3&) override { return true; }
    void     Shutdown() override {}
    void     Step(const float dt) override { steps.push_back(dt); }
    BodyID   CreateBody(const BodyDesc&) override { return INVALID_BODY; }
    void     DestroyBody(BodyID) override {}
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

struct CountingGame : IGameModule {
    int   updates = 0;
    float time    = 0.f;

    bool Init(const GameContext&) override { return true; }
    void Shutdown() override {}
    void Update(const float dt) override {
        ++updates;
        time += dt;
    }
    void SaveState(StateBlob&) override {}
    void LoadState(const StateBlob&) override {}
};

struct FixedWorld {
    CountingPhysics  physics;
    SceneManager     scene;
    MaterialRegistry materials;
    MeshRegistry     meshes;
    TextureRegistry  textures;
    PlayController   play;
    CountingGame     game;

    explicit FixedWorld(const uint32_t stepRate) {
        play.Init(&scene, &physics, &materials, &meshes, &textures);
        play.SetPhysicsSettings({0.f, -9.8f, 0.f}, stepRate);
        scene.CreateEntity("Empty");
        REQUIRE(play.Play());
        physics.steps.clear();
    }

    ~FixedWorld() {
        if (!play.IsEditing()) play.Stop();
    }

    // Steps run by `frames` frames of length dt
    size_t Frames(const int frames, const float dt) {
        const size_t before = physics.steps.size();
        for (int i = 0; i < frames; ++i) play.Update(dt, &game);
        return physics.steps.size() - before;
    }
};

} // namespace

TEST_SUITE("PlayController - fixed physics steps") {

    TEST_CASE("60 Hz at 60 fps: exactly one step per frame, for a long time") {
        FixedWorld w(60);
        for (int frame = 0; frame < 600; ++frame) {
            CAPTURE(frame);
            REQUIRE(w.Frames(1, 1.f / 60.f) == 1);
        }
        for (const float dt : w.physics.steps) CHECK(dt == doctest::Approx(1.f / 60.f));
        CHECK(w.game.updates == 600);
    }

    TEST_CASE("120 Hz at 60 fps: two steps per frame of half the length") {
        FixedWorld w(120);
        CHECK(w.Frames(60, 1.f / 60.f) == 120);
        for (const float dt : w.physics.steps) CHECK(dt == doctest::Approx(1.f / 120.f));
        CHECK(w.game.updates == 60); // the game still runs once per frame
    }

    TEST_CASE("30 Hz at 60 fps: a step every other frame") {
        FixedWorld w(30);
        CHECK(w.Frames(60, 1.f / 60.f) == 30);
    }

    TEST_CASE("A one-second hitch runs at most kMaxStepsPerFrame steps, and the backlog is dropped") {
        FixedWorld w(60);
        CHECK(w.Frames(1, 1.f) == PlayController::kMaxStepsPerFrame);
        CHECK(w.game.updates == 1);
        CHECK(w.game.time == doctest::Approx(1.f)); // the game sees the real frame time
        // Back to normal right away: no catching up on the dropped time
        CHECK(w.Frames(1, 1.f / 60.f) == 1);
    }

    TEST_CASE("Paused: nothing runs - Step advances exactly one fixed step") {
        FixedWorld w(120);
        w.play.Pause();
        CHECK(w.Frames(30, 1.f / 60.f) == 0);
        CHECK(w.game.updates == 0);

        w.play.StepOnce();
        CHECK(w.Frames(1, 1.f / 60.f) == 1);
        CHECK(w.physics.steps.back() == doctest::Approx(1.f / 120.f));
        CHECK(w.game.updates == 1);
        CHECK(w.Frames(5, 1.f / 60.f) == 0); // only once per request
    }

    TEST_CASE("stepRate 0: one step of the frame's length, as before Phase 21") {
        FixedWorld w(0);
        CHECK(w.Frames(1, 0.025f) == 1);
        CHECK(w.physics.steps.back() == doctest::Approx(0.025f));
        CHECK(w.Frames(1, 1.f) == 1);
        CHECK(w.physics.steps.back() == doctest::Approx(1.f));

        w.play.Pause();
        w.play.StepOnce();
        CHECK(w.Frames(1, 0.5f) == 1);
        CHECK(w.physics.steps.back() == doctest::Approx(PlayController::kStepDeltaTime));
    }

    TEST_CASE("Gravity reaches the physics world on Play and when it changes while playing, not in Edit") {
        FixedWorld w(60);
        REQUIRE_FALSE(w.physics.gravityCalls.empty());
        CHECK(w.physics.gravityCalls.back().y == -9.8f);

        const size_t calls = w.physics.gravityCalls.size();
        w.play.SetPhysicsSettings({0.f, -9.8f, 0.f}, 60); // unchanged: no call
        CHECK(w.physics.gravityCalls.size() == calls);
        w.play.SetPhysicsSettings({0.f, -2.f, 0.f}, 60);
        REQUIRE(w.physics.gravityCalls.size() == calls + 1);
        CHECK(w.physics.gravityCalls.back().y == -2.f);

        w.play.Stop();
        w.play.SetPhysicsSettings({0.f, -5.f, 0.f}, 60);
        CHECK(w.physics.gravityCalls.size() == calls + 1);
    }
}