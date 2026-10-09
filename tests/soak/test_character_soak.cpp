#include <doctest/doctest.h>
#include "camera_rig.hpp"
#include "play_controller.hpp"
#include "play_session.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "module_loader.hpp"
#include "math.hpp"

#include <cmath>
#include <random>
#include <string>
#include <vector>

// ── Character controller and follow camera soak (Phase 29, Step 6) ────────
// The real engine.physics.dll and a real scene: a walled arena with a ramp,
// a step and dynamic boxes, a player with nox.CharacterController and a
// camera with nox.ThirdPersonCamera.
//   1. 10000 random frames — random move / run / jump, random look, random
//      frame times (hitches included) and teleports — checking the rules
//      that must hold every frame.
//   2. 200 Play / Stop rounds through the editor's PlayController: the scene
//      comes back byte-identical and no body or character is left behind.

namespace {

constexpr int   kFrames     = 10000;
constexpr int   kPlayRounds = 200;
constexpr float kArena      = 12.f;  // inner half-size of the walled arena (m)
constexpr float kFloorSlack = 0.1f;  // feet may sink this far into the floor (character padding)

struct Rng {
    std::mt19937 engine{29};
    int   Int(const int lo, const int hi) { return std::uniform_int_distribution<int>(lo, hi)(engine); }
    float Float(const float lo, const float hi) { return std::uniform_real_distribution<float>(lo, hi)(engine); }
    bool  Chance(const float p) { return Float(0.f, 1.f) < p; }
};

bool Finite(const vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

float Distance(const vec3& a, const vec3& b) {
    const vec3 d = a - b;
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

EntityID AddBox(IScene& scene, const char* name, const vec3& position, const vec3& halfExtents,
                const MotionType motion, const vec3& rotation = {}) {
    const EntityID entity = scene.CreateEntity(name);
    scene.SetLocalPosition(entity, position);
    scene.SetLocalRotation(entity, rotation);
    RigidBodyDesc desc;
    desc.motion      = motion;
    desc.halfExtents = halfExtents;
    scene.SetRigidBody(entity, &desc);
    return entity;
}

// The arena: floor (top at y = 0), four tall walls, a 25-degree ramp, a
// step, a few dynamic boxes, the player and its follow camera
struct Arena {
    EntityID player = INVALID_ENTITY;
    EntityID camera = INVALID_ENTITY;

    explicit Arena(IScene& scene) {
        AddBox(scene, "Floor", {0.f, -0.5f, 0.f}, {kArena + 2.f, 0.5f, kArena + 2.f}, MotionType::Static);
        const float wall = kArena + 0.5f;
        AddBox(scene, "Wall N", {0.f, 5.f, -wall}, {kArena + 1.f, 5.f, 0.5f}, MotionType::Static);
        AddBox(scene, "Wall S", {0.f, 5.f, wall}, {kArena + 1.f, 5.f, 0.5f}, MotionType::Static);
        AddBox(scene, "Wall E", {wall, 5.f, 0.f}, {0.5f, 5.f, kArena + 1.f}, MotionType::Static);
        AddBox(scene, "Wall W", {-wall, 5.f, 0.f}, {0.5f, 5.f, kArena + 1.f}, MotionType::Static);
        AddBox(scene, "Ramp", {6.f, 0.5f, -6.f}, {2.f, 0.2f, 3.f}, MotionType::Static, {25.f, 0.f, 0.f});
        AddBox(scene, "Step", {-6.f, 0.15f, 6.f}, {1.5f, 0.15f, 1.5f}, MotionType::Static);
        for (int i = 0; i < 4; ++i)
            AddBox(scene, "Box", {-4.f + 2.5f * static_cast<float>(i), 0.5f, -3.f}, {0.4f, 0.4f, 0.4f},
                   MotionType::Dynamic);

        player = scene.CreateEntity("Player");
        REQUIRE(scene.Add<CharacterControllerComponent>(player) != nullptr);

        camera = scene.CreateEntity("Camera");
        ThirdPersonCameraComponent* rig = scene.Add<ThirdPersonCameraComponent>(camera);
        REQUIRE(rig != nullptr);
        rig->target = scene.GetEntityUUID(player);
    }
};

struct PhysicsWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;

    PhysicsWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
    }
    ~PhysicsWorld() {
        if (!physics) return; // the REQUIREs above failed
        physics->Shutdown();
        module.Destroy(physics);
    }

    // Bodies and characters the physics module still has
    uint32_t LiveObjects() const {
        static DebugBodyInfo buffer[512];
        return physics->GetDebugBodies(buffer, 512);
    }
};

// What the game does in Update: random move / run / jump requests
void RandomControls(Rng& rng, CharacterControllerComponent& controller) {
    if (rng.Chance(0.05f)) {
        const float speed = rng.Chance(0.3f) ? 7.f : 4.f;
        const float angle = rng.Float(-Math::PI, Math::PI);
        const float amount = rng.Chance(0.15f) ? 0.f : rng.Float(0.2f, 1.f);
        controller.moveVelocity = {std::sin(angle) * speed * amount, 0.f, std::cos(angle) * speed * amount};
    }
    if (rng.Chance(0.03f)) controller.jumpSpeed = 6.f;
}

// Mostly 60 fps, sometimes a hitch, sometimes very short frames
float RandomFrameTime(Rng& rng) {
    if (rng.Chance(0.02f)) return rng.Float(0.05f, 0.25f);
    if (rng.Chance(0.05f)) return rng.Float(0.0005f, 0.004f);
    return rng.Float(1.f / 75.f, 1.f / 50.f);
}

} // namespace

TEST_SUITE("Soak - Character and camera") {

    TEST_CASE("10000 random frames keep every per-frame rule") {
        PhysicsWorld world;
        SceneManager scene;
        const Arena  arena(scene);

        PlaySession session;
        session.SetPhysicsSettings({0.f, -9.81f, 0.f}, 60);
        session.Begin(&scene, world.physics);
        REQUIRE(session.CharacterCount() == 1);

        Rng rng;
        for (int frame = 0; frame < kFrames; ++frame) {
            CAPTURE(frame);
            CharacterControllerComponent* controller = scene.Get<CharacterControllerComponent>(arena.player);
            ThirdPersonCameraComponent*   rig        = scene.Get<ThirdPersonCameraComponent>(arena.camera);
            REQUIRE(controller != nullptr);
            REQUIRE(rig != nullptr);

            RandomControls(rng, *controller);

            // Random look, mouse and stick, wild values included
            const vec2 mouse = rng.Chance(0.3f) ? vec2{rng.Float(-80.f, 80.f), rng.Float(-80.f, 80.f)} : vec2{};
            const vec2 stick = rng.Chance(0.3f) ? vec2{rng.Float(-1.f, 1.f), rng.Float(-1.f, 1.f)} : vec2{};
            CameraRig::ApplyLook(*rig, mouse, stick, 1.f / 60.f);

            // Now and then a teleport from the Inspector, inside the arena
            if (rng.Chance(0.002f)) {
                scene.SetLocalPosition(arena.player, {rng.Float(-8.f, 8.f), rng.Float(0.f, 3.f), rng.Float(-8.f, 8.f)});
                session.OnTransformEdited(arena.player);
            }

            session.Tick(RandomFrameTime(rng), nullptr);

            // ── The player ──
            vec3 feet, rotation, scale;
            scene.GetLocalTransform(arena.player, &feet, &rotation, &scale);
            REQUIRE(Finite(feet));
            REQUIRE(Finite(controller->velocity));
            CHECK(feet.y > -kFloorSlack);                 // never through the floor
            CHECK(std::fabs(feet.x) < kArena);            // never through a wall
            CHECK(std::fabs(feet.z) < kArena);
            if (controller->grounded) CHECK(controller->velocity.y <= 0.1f + 1e-3f);

            // ── The camera ──
            vec3 eye, look, unused;
            scene.GetLocalTransform(arena.camera, &eye, &look, &unused);
            REQUIRE(Finite(eye));
            REQUIRE(Finite(rig->smoothedPivot));
            CHECK(rig->pitch >= rig->minPitch);
            CHECK(rig->pitch <= rig->maxPitch);
            CHECK(rig->yaw >= -180.f);
            CHECK(rig->yaw <= 180.f);
            CHECK(rig->currentDistance >= 0.f);
            CHECK(rig->currentDistance <= rig->distance + 1e-3f);
            CHECK(Distance(eye, rig->smoothedPivot) <= rig->distance + 1e-2f);
        }

        session.End();
        CHECK(world.LiveObjects() == 0);
    }

    TEST_CASE("200 Play and Stop rounds restore the scene and leave nothing behind") {
        PhysicsWorld world;
        SceneManager scene;
        const Arena  arena(scene);

        PlayController play;
        play.Init(&scene, world.physics, nullptr, nullptr, nullptr);
        play.SetPhysicsSettings({0.f, -9.81f, 0.f}, 60);

        std::string before;
        REQUIRE(SceneSerializer::SaveToString(before, &scene).ok);

        Rng rng;
        for (int round = 0; round < kPlayRounds; ++round) {
            CAPTURE(round);
            REQUIRE(play.Play());
            CHECK(world.LiveObjects() > 0);

            // A few random frames; Stop restores the scene, so the player is
            // looked up again every round
            const EntityID player = scene.FindEntityByName("Player");
            REQUIRE(player != INVALID_ENTITY);
            const int frames = rng.Int(1, 40);
            for (int f = 0; f < frames; ++f) {
                if (CharacterControllerComponent* controller = scene.Get<CharacterControllerComponent>(player))
                    RandomControls(rng, *controller);
                if (rng.Chance(0.1f)) play.Pause();
                if (rng.Chance(0.1f)) play.Resume();
                if (rng.Chance(0.05f)) play.StepOnce();
                play.Update(RandomFrameTime(rng), nullptr);
            }

            play.Stop();
            CHECK(world.LiveObjects() == 0);

            std::string after;
            REQUIRE(SceneSerializer::SaveToString(after, &scene).ok);
            CHECK(after == before); // runtime fields are Transient: nothing of the round is saved
        }
    }
}