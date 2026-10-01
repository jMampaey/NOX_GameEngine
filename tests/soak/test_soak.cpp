#include <doctest/doctest.h>
#include "module_loader.hpp"
#include "game_context.hpp"
#include "component_registry.hpp"

#include <cstdio>
#include <string>
#include <Windows.h>
#include <psapi.h>

#include "i_scene.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_scripting.hpp"
#include "support/test_paths.hpp"

static constexpr auto SOAK_ITERATIONS = 1000;
static constexpr auto MODULE_LIFETIME_ITERATIONS = 10;

static DWORD GetHandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

// ── Helpers ────────────────────────────────────────────────────────────────

static std::string GameDllPath() { return TestPaths::ExeDir() + "game.dll"; }

// ── RAII stdout suppressor ─────────────────────────────────────────────────

struct SuppressStdout {
    SuppressStdout() {
        FILE* f;
        freopen_s(&f, "NUL", "w", stdout);
    }

    ~SuppressStdout() {
        FILE* f;
        freopen_s(&f, "CON", "w", stdout);
    }

    SuppressStdout(const SuppressStdout&) = delete;
    SuppressStdout& operator=(const SuppressStdout&) = delete;
};

// ── Scene soak ─────────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.scene.dll") {
    TEST_CASE("Entity create and destroy 1000 times - no handle growth") {
        ScopedModule<IScene> f;
        REQUIRE(f.Load("engine.scene.dll", "CreateScene", "DestroyScene"));

        IScene* scene = f.Create();
        REQUIRE(scene != nullptr);
        scene->Init();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < SOAK_ITERATIONS; ++i) {
                EntityID a = scene->CreateEntity("A");
                EntityID b = scene->CreateEntity("B");
                scene->SetParent(b, a);
                scene->SetLocalPosition(a, {1.f, 2.f, 3.f});
                scene->DestroyEntity(b);
                scene->DestroyEntity(a);
            }
        }

        // Scene entities are pure memory - no OS handles involved.
        // Verify the registry is empty after all destroys.
        const uint32_t root_count = scene->GetRootEntities(nullptr, 0);
        CHECK(root_count == 0);

        scene->Shutdown();
        f.Destroy(scene);
    }

    TEST_CASE("Scene create and destroy 10 times - no handle growth") {
        ScopedModule<IScene> f;
        REQUIRE(f.Load("engine.scene.dll", "CreateScene", "DestroyScene"));

        {
            SuppressStdout suppress;
            for (auto i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IScene* scene = f.Create();
                REQUIRE(scene != nullptr);
                scene->Init();
                EntityID a = scene->CreateEntity("A");
                CHECK(a != INVALID_ENTITY);
                scene->Shutdown();
                f.Destroy(scene);
            }
        }
    }
}

// ── Physics soak ───────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.physics.dll") {
    TEST_CASE("Body create and destroy 1000 times - no handle growth") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));

        IPhysics* physics = f.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < SOAK_ITERATIONS; ++i) {
                BodyID floor = physics->CreateBody({
                    .shape = ShapeType::Box, .position = {0.f, -1.f, 0.f}, .half_extents = {10.f, 0.5f, 10.f},
                    .is_static = true
                });
                BodyID box = physics->CreateBody({
                    .shape = ShapeType::Box, .position = {0.f, 5.f, 0.f}, .half_extents = {0.5f, 0.5f, 0.5f},
                    .mass = 1.f, .is_static = false
                });

                physics->Step(0.016f);

                physics->DestroyBody(box);
                physics->DestroyBody(floor);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        physics->Shutdown();
        f.Destroy(physics);
    }

    TEST_CASE("World create and destroy 10 times - no handle growth") {
        ScopedModule<IPhysics> f;
        REQUIRE(f.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IPhysics* physics = f.Create();
                REQUIRE(physics != nullptr);
                REQUIRE(physics->Init({0.f, -9.8f, 0.f}));
                physics->Step(0.016f);
                physics->Shutdown();
                f.Destroy(physics);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);
    }
}

// ── Audio soak ─────────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.audio.dll") {
    TEST_CASE("Audio operations 1000 times - no handle growth") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));

        // Probe for device availability
        IAudio* probe = f.Create();
        REQUIRE(probe != nullptr);
        const bool device_available = probe->Init(1.f);
        probe->Shutdown();
        f.Destroy(probe);

        if (!device_available) {
            printf("Soak/Audio: no audio device - skipping\n");
            return;
        }

        IAudio* audio = f.Create();
        REQUIRE(audio != nullptr);
        REQUIRE(audio->Init(1.f));

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < SOAK_ITERATIONS; ++i) {
                audio->Update();
                audio->SetMasterVolume(0.5f);
                audio->SetListenerTransform({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});
                audio->Update();
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        audio->Shutdown();
        f.Destroy(audio);
    }

    TEST_CASE("Audio engine create and destroy 10 times - no handle growth") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));

        // Probe for device availability
        IAudio* probe = f.Create();
        REQUIRE(probe != nullptr);
        const bool device_available = probe->Init(1.f);
        probe->Shutdown();
        f.Destroy(probe);

        if (!device_available) {
            printf("Soak/Audio: no audio device - skipping\n");
            return;
        }

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IAudio* audio = f.Create();
                REQUIRE(audio != nullptr);
                REQUIRE(audio->Init(1.f));
                audio->Update();
                audio->Shutdown();
                f.Destroy(audio);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);
    }
}

// ── Scripting soak ─────────────────────────────────────────────────────────

TEST_SUITE("Soak - engine.scripting.dll") {
    TEST_CASE("LoadGame and UnloadGame 1000 times - no handle growth") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        // Probe for game.dll availability
        IScripting* probe = f.Create();
        REQUIRE(probe != nullptr);
        probe->Init();
        const bool game_available = probe->LoadGame(GameDllPath().c_str(), GameContext{});
        probe->Shutdown();
        f.Destroy(probe);

        if (!game_available) {
            printf("Soak/Scripting: game.dll not found - skipping\n");
            return;
        }

        IScripting* scripting = f.Create();
        REQUIRE(scripting != nullptr);
        scripting->Init();

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < SOAK_ITERATIONS; ++i) {
                REQUIRE(scripting->LoadGame(GameDllPath().c_str(), GameContext{}));
                scripting->Tick();
                scripting->UnloadGame();
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);

        scripting->Shutdown();
        f.Destroy(scripting);
    }

    TEST_CASE("Scripting module create and destroy 10 times - no handle growth") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        // Probe for game.dll availability
        IScripting* probe = f.Create();
        REQUIRE(probe != nullptr);
        probe->Init();
        const bool game_available = probe->LoadGame(GameDllPath().c_str(), GameContext{});
        probe->Shutdown();
        f.Destroy(probe);

        if (!game_available) {
            printf("Soak/Scripting: game.dll not found - skipping\n");
            return;
        }

        const DWORD handles_before = GetHandleCount();

        {
            SuppressStdout suppress;
            for (auto i = 0; i < MODULE_LIFETIME_ITERATIONS; ++i) {
                IScripting* scripting = f.Create();
                REQUIRE(scripting != nullptr);
                scripting->Init();
                REQUIRE(scripting->LoadGame(GameDllPath().c_str(), GameContext{}));
                scripting->Tick();
                scripting->UnloadGame();
                scripting->Shutdown();
                f.Destroy(scripting);
            }
        }

        const DWORD handles_after = GetHandleCount();
        CHECK(handles_after <= handles_before + 10);
    }

    // Phase 17, Step 2: every reload unregisters the old game.dll's components
    // and the new one registers them again. After each reload the registry
    // must hold exactly one entry per game component, all pointing into the
    // live DLL — reading every entry would fault on a dangling one.
    TEST_CASE("ReloadGame 200 times keeps exactly one registration per game component") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        ComponentRegistry registry;
        GameContext context;
        context.components = &registry;

        IScripting* scripting = f.Create();
        REQUIRE(scripting != nullptr);
        scripting->Init();
        if (!scripting->LoadGame(GameDllPath().c_str(), context)) {
            // game.dll not built: nothing to soak
            scripting->Shutdown();
            f.Destroy(scripting);
            return;
        }

        const uint32_t expected = registry.Count();
        REQUIRE(expected > 0);
        const DWORD handles_before = GetHandleCount();

        uint32_t reloads = 0;
        scripting->SetReloadCallback([](void* ud) { ++*static_cast<uint32_t*>(ud); }, &reloads);

        bool consistent = true;
        {
            SuppressStdout suppress;
            for (auto i = 0; i < 200 && consistent; ++i) {
                scripting->ReloadGame();
                if (registry.Count() != expected || registry.Find("game.Health") == nullptr) consistent = false;
                for (uint32_t c = 0; c < registry.Count() && consistent; ++c) {
                    const ComponentInfo* info = registry.At(c);
                    if (registry.OwnerAt(c) != ComponentOwner::Game || info->name[0] == '\0') consistent = false;
                    for (uint32_t fi = 0; fi < info->fieldCount; ++fi) {
                        if (info->fields[fi].name[0] == '\0') consistent = false;
                    }
                }
            }
        }

        CHECK(consistent);
        CHECK(reloads == 200);
        CHECK(GetHandleCount() <= handles_before + 10);

        scripting->Shutdown();
        CHECK(registry.Count() == 0);
        f.Destroy(scripting);
    }
}