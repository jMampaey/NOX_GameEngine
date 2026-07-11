#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"

#include <cmath>
#include <cstdio>

static constexpr auto EPSILON = 1e-3f;
static bool Near(float a, float b) { return fabsf(a - b) < EPSILON; }

// ── Physics regression baseline ────────────────────────────────────────────
// Golden values captured from a known-good simulation run.
// If any checkpoint changes, something in the physics configuration changed —
// step count, gravity, body limits, or Jolt version.
// To recapture: build with CAPTURE_BASELINE defined, run, copy printed values.

TEST_SUITE("Physics - regression baseline") {
    TEST_CASE("Falling sphere position after 60 steps matches golden value") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));

        IPhysics* physics = f.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 10.f, 0.f};
        desc.mass = 1.f;

        BodyID id = physics->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        static constexpr float STEP_DT = 1.f / 60.f;

        for (auto i = 0; i < 60; ++i) physics->Step(STEP_DT);

        vec3 pos = {};
        physics->GetTransform(id, &pos, nullptr);

#ifdef CAPTURE_BASELINE
        printf("BASELINE 60:  pos = (%.6f, %.6f, %.6f)\n", pos.x, pos.y, pos.z);
#else
        CHECK(Near(pos.x, 0.f)); CHECK(Near(pos.y, 5.103084f)); CHECK(Near(pos.z, 0.f));
#endif

        physics->Shutdown();
        f.Destroy(physics);
    }

    TEST_CASE("Falling sphere trajectory matches golden values at multiple checkpoints") {
        // Checks positions at 1s, 2s, 5s, and 10s to catch slow numerical drift
        // that a single snapshot at 1s might miss.
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));

        IPhysics* physics = f.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 100.f, 0.f}; // high enough to fall freely for 10s
        desc.mass = 1.f;

        BodyID id = physics->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        static constexpr float STEP_DT = 1.f / 60.f;
        static constexpr auto STEPS_1S = 60;
        static constexpr auto STEPS_2S = 120;
        static constexpr auto STEPS_5S = 300;
        static constexpr auto STEPS_10S = 600;

        struct Checkpoint {
            int step;
            float expectedY;
        };
        static constexpr Checkpoint kCheckpoints[] = {
            {STEPS_1S, 95.103065f}, {STEPS_2S, 80.890091f}, {STEPS_5S, -13.209502f}, {STEPS_10S, -318.042389f},
            // sphere has passed through — free fall only
        };

        auto step = 0;
        vec3 pos = {};

        for (const auto& [currentStep, expectedY]: kCheckpoints) {
            while (step < currentStep) {
                physics->Step(STEP_DT);
                ++step;
            }
            physics->GetTransform(id, &pos, nullptr);

#ifdef CAPTURE_BASELINE
            printf("BASELINE step=%d: pos = (%.6f, %.6f, %.6f)\n", currentStep, pos.x, pos.y, pos.z);
#else
            CHECK(Near(pos.x, 0.f)); CHECK(Near(pos.y, expectedY)); CHECK(Near(pos.z, 0.f));
#endif
        }

        physics->Shutdown();
        f.Destroy(physics);
    }

    TEST_CASE("Static floor does not move after 60 steps") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));

        IPhysics* physics = f.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        BodyDesc desc;
        desc.shape = ShapeType::Box;
        desc.half_extents = {10.f, 0.5f, 10.f};
        desc.position = {0.f, 0.f, 0.f};
        desc.is_static = true;

        BodyID id = physics->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        for (auto i = 0; i < 60; ++i) physics->Step(1.f / 60.f);

        vec3 pos = {};
        physics->GetTransform(id, &pos, nullptr);

        CHECK(Near(pos.x, 0.f));
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));

        physics->Shutdown();
        f.Destroy(physics);
    }
}
