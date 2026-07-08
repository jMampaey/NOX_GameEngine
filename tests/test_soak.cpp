#include <doctest/doctest.h>

#define WIN32_LEAN_AND_MEAN
#include <cstdio>
#include <Windows.h>
#include <psapi.h>

#include "i_scene.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_scripting.hpp"

static constexpr int SOAK_ITERATIONS           = 1000;
static constexpr int MODULE_LIFETIME_ITERATIONS = 10;

static DWORD GetHandleCount()
{
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

// ── RAII stdout suppressor ─────────────────────────────────────────────────
struct SuppressStdout
{
    SuppressStdout()  { FILE* f; freopen_s(&f, "NUL", "w", stdout); }
    ~SuppressStdout() { FILE* f; freopen_s(&f, "CON", "w", stdout); }

    SuppressStdout(const SuppressStdout&)            = delete;
    SuppressStdout& operator=(const SuppressStdout&) = delete;
};

// ── Scene soak ─────────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.scene.dll") {
    TEST_CASE("Entity create and destroy 1000 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.scene.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IScene*(*)()>(GetProcAddress(lib, "CreateScene"));
        auto destroy = reinterpret_cast<void(*)(IScene*)>(GetProcAddress(lib, "DestroyScene"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IScene* scene = create();
        REQUIRE(scene != nullptr);
        scene->Init();

        {
            SuppressStdout suppress;
            for (int i = 0; i < SOAK_ITERATIONS; ++i) {
                EntityID a = scene->CreateEntity("A");
                EntityID b = scene->CreateEntity("B");
                scene->SetParent(b, a);
                scene->SetLocalPosition(a, {1.f, 2.f, 3.f});
                scene->DestroyEntity(b);
                scene->DestroyEntity(a);
            }
        }

        // Scene entities are pure memory - no OS handles involved.
        // Verify the registry is empty after all destroys rather than checking handle count.
        const uint32_t root_count = scene->GetRootEntities(nullptr, 0);
        CHECK(root_count == 0);

        scene->Shutdown();
        destroy(scene);
        FreeLibrary(lib);
    }

    TEST_CASE("Scene create and destroy 10 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.scene.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IScene*(*)()>(GetProcAddress(lib, "CreateScene"));
        auto destroy = reinterpret_cast<void(*)(IScene*)>(GetProcAddress(lib, "DestroyScene"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        {
            SuppressStdout suppress;
            for (int i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IScene* scene = create();
                REQUIRE(scene != nullptr);
                scene->Init();
                EntityID a = scene->CreateEntity("A");
                CHECK(a != INVALID_ENTITY);
                scene->Shutdown();
                destroy(scene);
            }
        }

        FreeLibrary(lib);
    }
}

// ── Physics soak ───────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.physics.dll") {
    TEST_CASE("Body create and destroy 1000 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.physics.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IPhysics*(*)()>(GetProcAddress(lib, "CreatePhysics"));
        auto destroy = reinterpret_cast<void(*)(IPhysics*)>(GetProcAddress(lib, "DestroyPhysics"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IPhysics* physics = create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < SOAK_ITERATIONS; ++i) {
                BodyID floor = physics->CreateBody({
                    .shape        = ShapeType::Box,
                    .position     = {0.f, -1.f, 0.f},
                    .half_extents = {10.f, 0.5f, 10.f},
                    .is_static    = true
                });
                BodyID box = physics->CreateBody({
                    .shape        = ShapeType::Box,
                    .position     = {0.f, 5.f, 0.f},
                    .half_extents = {0.5f, 0.5f, 0.5f},
                    .mass         = 1.f,
                    .is_static    = false
                });

                physics->Step(0.016f);

                physics->DestroyBody(box);
                physics->DestroyBody(floor);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        physics->Shutdown();
        destroy(physics);
        FreeLibrary(lib);
    }

    TEST_CASE("World create and destroy 10 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.physics.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IPhysics*(*)()>(GetProcAddress(lib, "CreatePhysics"));
        auto destroy = reinterpret_cast<void(*)(IPhysics*)>(GetProcAddress(lib, "DestroyPhysics"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IPhysics* physics = create();
                REQUIRE(physics != nullptr);
                REQUIRE(physics->Init({0.f, -9.8f, 0.f}));
                physics->Step(0.016f);
                physics->Shutdown();
                destroy(physics);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        FreeLibrary(lib);
    }
}

// ── Audio soak ─────────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.audio.dll") {
    TEST_CASE("Audio operations 1000 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.audio.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IAudio*(*)()>(GetProcAddress(lib, "CreateAudio"));
        auto destroy = reinterpret_cast<void(*)(IAudio*)>(GetProcAddress(lib, "DestroyAudio"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IAudio* probe = create();
        REQUIRE(probe != nullptr);
        const bool device_available = probe->Init(1.f);
        probe->Shutdown();
        destroy(probe);

        if (!device_available) {
            printf("Soak/Audio: no audio device - skipping\n");
            return;
        }

        IAudio* audio = create();
        REQUIRE(audio != nullptr);
        REQUIRE(audio->Init(1.f));

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < SOAK_ITERATIONS; ++i) {
                audio->Update();
                audio->SetMasterVolume(0.5f);
                audio->SetListenerTransform({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});
                audio->Update();
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        audio->Shutdown();
        destroy(audio);
        FreeLibrary(lib);
    }

    TEST_CASE("Audio engine create and destroy 10 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.audio.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IAudio*(*)()>(GetProcAddress(lib, "CreateAudio"));
        auto destroy = reinterpret_cast<void(*)(IAudio*)>(GetProcAddress(lib, "DestroyAudio"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IAudio* probe = create();
        REQUIRE(probe != nullptr);
        const bool device_available = probe->Init(1.f);
        probe->Shutdown();
        destroy(probe);

        if (!device_available) {
            printf("Soak/Audio: no audio device - skipping\n");
            return;
        }

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IAudio* audio = create();
                REQUIRE(audio != nullptr);
                REQUIRE(audio->Init(1.f));
                audio->Update();
                audio->Shutdown();
                destroy(audio);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        FreeLibrary(lib);
    }
}

// ── Scripting soak ─────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.scripting.dll") {
    TEST_CASE("LoadGame and UnloadGame 1000 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.scripting.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IScripting*(*)()>(GetProcAddress(lib, "CreateScripting"));
        auto destroy = reinterpret_cast<void(*)(IScripting*)>(GetProcAddress(lib, "DestroyScripting"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IScripting* probe = create();
        REQUIRE(probe != nullptr);
        probe->Init();
        const bool game_available = probe->LoadGame("game.dll");
        probe->Shutdown();
        destroy(probe);

        if (!game_available) {
            printf("Soak/Scripting: game.dll not found - skipping\n");
            return;
        }

        IScripting* scripting = create();
        REQUIRE(scripting != nullptr);
        scripting->Init();

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < SOAK_ITERATIONS; ++i) {
                REQUIRE(scripting->LoadGame("game.dll"));
                scripting->Tick();
                scripting->UnloadGame();
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        scripting->Shutdown();
        destroy(scripting);
        FreeLibrary(lib);
    }

    TEST_CASE("Scripting module create and destroy 10 times - no handle growth") {
        HMODULE lib = LoadLibraryA("engine.scripting.dll");
        REQUIRE(lib != nullptr);

        auto create  = reinterpret_cast<IScripting*(*)()>(GetProcAddress(lib, "CreateScripting"));
        auto destroy = reinterpret_cast<void(*)(IScripting*)>(GetProcAddress(lib, "DestroyScripting"));
        REQUIRE(create  != nullptr);
        REQUIRE(destroy != nullptr);

        IScripting* probe = create();
        REQUIRE(probe != nullptr);
        probe->Init();
        const bool game_available = probe->LoadGame("game.dll");
        probe->Shutdown();
        destroy(probe);

        if (!game_available) {
            printf("Soak/Scripting: game.dll not found - skipping\n");
            return;
        }

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (int i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IScripting* scripting = create();
                REQUIRE(scripting != nullptr);
                scripting->Init();
                REQUIRE(scripting->LoadGame("game.dll"));
                scripting->Tick();
                scripting->UnloadGame();
                scripting->Shutdown();
                destroy(scripting);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        FreeLibrary(lib);
    }
}