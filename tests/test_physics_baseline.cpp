#include <doctest/doctest.h>
#include "i_physics.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cmath>
#include <cstdio>

static constexpr float EPSILON = 1e-3f;
static bool Near(float a, float b) { return fabsf(a - b) < EPSILON; }

// ── Physics regression baseline ────────────────────────────────────────────
// These golden values were captured from a known-good simulation run.
// If they change, something in the physics configuration changed —
// step count, gravity, body limits, or Jolt version.
// To update: run with CAPTURE_BASELINE defined, copy the printed values here.

TEST_SUITE("Physics - regression baseline") {
    TEST_CASE("Falling sphere position after 60 steps matches golden value") {
        HMODULE lib = LoadLibraryA("engine.physics.dll");
        REQUIRE(lib != nullptr);

        auto create = reinterpret_cast<IPhysics*(*)()>(GetProcAddress(lib, "CreatePhysics"));
        auto destroy = reinterpret_cast<void(*)(IPhysics*)>(GetProcAddress(lib, "DestroyPhysics"));
        REQUIRE(create != nullptr);
        REQUIRE(destroy != nullptr);

        IPhysics* physics = create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        BodyDesc desc;
        desc.shape = ShapeType::Sphere;
        desc.radius = 0.5f;
        desc.position = {0.f, 10.f, 0.f};
        desc.mass = 1.f;
        desc.is_static = false;

        BodyID id = physics->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        // Fixed step count — must never change or baseline is invalid
        static constexpr int STEP_COUNT = 60;
        static constexpr float STEP_DT = 1.f / 60.f;

        for (int i = 0; i < STEP_COUNT; ++i) physics->Step(STEP_DT);

        vec3 pos = {};
        physics->GetTransform(id, &pos, nullptr);

#ifdef CAPTURE_BASELINE
        // Run once with CAPTURE_BASELINE defined to print golden values,
        // then paste them into the CHECK lines below
        printf("BASELINE: pos = (%.6f, %.6f, %.6f)\n", pos.x, pos.y, pos.z);
#else
        // ── Golden values ──────────────────────────────────────────────────
        // Captured: Jolt 5.5.0, gravity (0, -9.8, 0), 60 steps at 1/60s
        CHECK(Near(pos.x, 0.f)); CHECK(Near(pos.y, 5.103084f)); CHECK(Near(pos.z, 0.f));
#endif

        physics->Shutdown();
        destroy(physics);
        FreeLibrary(lib);
    }

    TEST_CASE("Static floor does not move after 60 steps") {
        HMODULE lib = LoadLibraryA("engine.physics.dll");
        REQUIRE(lib != nullptr);

        auto create = reinterpret_cast<IPhysics*(*)()>(GetProcAddress(lib, "CreatePhysics"));
        auto destroy = reinterpret_cast<void(*)(IPhysics*)>(GetProcAddress(lib, "DestroyPhysics"));
        REQUIRE(create != nullptr);
        REQUIRE(destroy != nullptr);

        IPhysics* physics = create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        BodyDesc desc;
        desc.shape = ShapeType::Box;
        desc.half_extents = {10.f, 0.5f, 10.f};
        desc.position = {0.f, 0.f, 0.f};
        desc.is_static = true;

        BodyID id = physics->CreateBody(desc);
        REQUIRE(id != INVALID_BODY);

        for (int i = 0; i < 60; ++i) physics->Step(1.f / 60.f);

        vec3 pos = {};
        physics->GetTransform(id, &pos, nullptr);

        // Static body must never move regardless of Jolt version
        CHECK(Near(pos.x, 0.f));
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));

        physics->Shutdown();
        destroy(physics);
        FreeLibrary(lib);
    }
}
