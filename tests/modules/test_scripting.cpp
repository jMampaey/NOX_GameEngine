#include <doctest/doctest.h>
#include "i_scripting.hpp"
#include "game_context.hpp"
#include "component_registry.hpp"
#include "module_loader.hpp"
#include "scene_manager.hpp"
#include "support/test_paths.hpp"

#include <cstring>
#include <string>

// ── Helpers ────────────────────────────────────────────────────────────────

// Relative to the test executable, not the working directory (see test_paths.hpp)
static std::string GameDllPath() { return TestPaths::ExeDir() + "game.dll"; }

// The game's score, read through its own SaveState. GameModule's GameState
// starts with `int score` (game/src/game_module.hpp); Update adds 1 per call.
static int Score(IGameModule* game) {
    StateBlob blob;
    game->SaveState(blob);
    int score = -1;
    if (blob.size >= sizeof(int)) memcpy(&score, blob.data, sizeof(int));
    return score;
}

// ── Fixture ────────────────────────────────────────────────────────────────

struct ScriptingFixture {
    ScopedModule<IScripting> mod;

    ScriptingFixture() { mod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"); }

    [[nodiscard]] bool Valid() const { return mod.Valid(); }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Scripting - DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));
    }

    TEST_CASE("CreateScripting returns a non-null pointer") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        IScripting* s = f.Create();
        CHECK(s != nullptr);
        f.Destroy(s);
    }

    TEST_CASE("Init and Shutdown without LoadGame does not crash") {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        IScripting* s = f.Create();
        REQUIRE(s != nullptr);
        CHECK(s->Init());
        s->Shutdown();
        f.Destroy(s);
    }
}

// ── LoadGame / UnloadGame ──────────────────────────────────────────────────

TEST_SUITE("Scripting - LoadGame") {
    TEST_CASE("LoadGame with null path returns false and does not crash") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        bool result = s->LoadGame(nullptr, GameContext{});
        CHECK_FALSE(result);
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("LoadGame with a non-existent path returns false") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        bool result = s->LoadGame("does_not_exist.dll", GameContext{});
        CHECK_FALSE(result);
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("LoadGame with game.dll returns true and GetGame is non-null") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        bool loaded = s->LoadGame(GameDllPath().c_str(), GameContext{});
        REQUIRE(loaded);
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("UnloadGame clears GetGame to null") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));
        s->UnloadGame();
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("UnloadGame is safe to call when no game is loaded") {
        const ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        // Should not crash
        s->UnloadGame();
        s->UnloadGame();

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── ReloadGame ─────────────────────────────────────────────────────────────

TEST_SUITE("Scripting - ReloadGame") {
    TEST_CASE("ReloadGame without a prior LoadGame does not crash") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        // No game loaded - should print a warning and return cleanly
        s->ReloadGame();
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("ReloadGame leaves a live IGameModule after completion") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));
        s->ReloadGame();

        // After reload the module should still be live
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("Reload callback fires after ReloadGame") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        auto callCount = 0;
        s->SetReloadCallback([](void* ud) { ++*static_cast<int*>(ud); }, &callCount);

        s->ReloadGame();
        CHECK(callCount == 1);

        s->ReloadGame();
        CHECK(callCount == 2);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("SetReloadCallback with nullptr clears the callback") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        auto callCount = 0;
        s->SetReloadCallback([](void* ud) { ++*static_cast<int*>(ud); }, &callCount);
        s->SetReloadCallback(nullptr, nullptr);

        s->ReloadGame();
        CHECK(callCount == 0); // callback was cleared

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── State preservation ─────────────────────────────────────────────────────

TEST_SUITE("Scripting - state preservation") {
    TEST_CASE("StateBlob fits within its declared capacity") {
        static_assert(StateBlob::MAX_SIZE >= 4096, "StateBlob capacity dropped below minimum");
        CHECK(StateBlob::MAX_SIZE >= 4096);
    }

    TEST_CASE("StateBlob zero-initialises correctly") {
        constexpr StateBlob blob;
        CHECK(blob.size == 0);
        CHECK(blob.data[0] == 0);
    }

    TEST_CASE("ReloadGame preserves state across the boundary") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        IGameModule* game = s->GetGame();
        REQUIRE(game != nullptr);
        for (auto i = 0; i < 10; ++i) game->Update(0.016f);
        CHECK(Score(game) == 10);

        // Reload - SaveState runs on the old module, LoadState on the new one
        s->ReloadGame();

        REQUIRE(s->GetGame() != nullptr);
        CHECK(Score(s->GetGame()) == 10); // the state really arrived

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── Reload while game.dll is being written ─────────────────────────────────

TEST_SUITE("Scripting - reload of a game.dll that isn't ready") {
    TEST_CASE("A reload that can't copy game.dll keeps the running game and its state, then retries") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        IGameModule* original = s->GetGame();
        REQUIRE(original != nullptr);
        for (auto i = 0; i < 7; ++i) original->Update(0.016f);

        auto reloads = 0;
        s->SetReloadCallback([](void* ud) { ++*static_cast<int*>(ud); }, &reloads);

        // Hold game.dll open exclusively, like the linker does while writing it:
        // CopyFile fails with a sharing violation (error 32)
        HANDLE lock = CreateFileA(GameDllPath().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(lock != INVALID_HANDLE_VALUE);

        s->ReloadGame();
        CHECK(s->GetGame() == original); // untouched: not shut down, not replaced
        CHECK(Score(original) == 7);
        CHECK(reloads == 0);

        s->Tick(); // too early for the retry — still the original
        CHECK(s->GetGame() == original);

        CloseHandle(lock); // "the linker finished"
        Sleep(400);        // past the retry delay
        s->Tick();         // the scheduled retry

        // (A pointer comparison can't prove the module changed — the new one may
        // be allocated at the old one's address — so the callback does)
        REQUIRE(s->GetGame() != nullptr);
        CHECK(reloads == 1);               // the reload completed...
        CHECK(Score(s->GetGame()) == 7);   // ...with the state carried over

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("Two reloads in a row within the same millisecond don't collide on the temp copy") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        auto reloads = 0;
        s->SetReloadCallback([](void* ud) { ++*static_cast<int*>(ud); }, &reloads);

        // Each reload stages a new copy while the previous copy is still
        // loaded; identical temp names would make the copy fail (and retry)
        s->ReloadGame();
        s->ReloadGame();
        CHECK(reloads == 2);
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── The scene belongs to the editor (Phase 14) ─────────────────────────────

TEST_SUITE("Scripting - the scene survives game reloads") {
    TEST_CASE("Hot-reloading game.dll leaves the scene's entities and transforms unchanged") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        SceneManager scene;
        const EntityID floor = scene.CreateEntity("Floor");
        const EntityID box   = scene.CreateEntity("Box");
        scene.SetLocalPosition(floor, {0.f, -1.f, 0.f});
        scene.SetLocalPosition(box, {0.25f, 5.f, -0.5f});

        GameContext context;
        context.scene = &scene;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));
        for (auto i = 0; i < 5; ++i) s->GetGame()->Update(0.016f);

        s->ReloadGame();
        REQUIRE(s->GetGame() != nullptr);
        s->GetGame()->Update(0.016f);
        s->UnloadGame(); // even without any game, the scene stays

        CHECK(scene.GetAllEntities(nullptr, 0) == 2);
        vec3 position, rotation, scale;
        scene.GetLocalTransform(box, &position, &rotation, &scale);
        CHECK(position == vec3{0.25f, 5.f, -0.5f});
        scene.GetLocalTransform(floor, &position, &rotation, &scale);
        CHECK(position == vec3{0.f, -1.f, 0.f});

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── Tick ───────────────────────────────────────────────────────────────────

TEST_SUITE("Scripting - Tick") {
    TEST_CASE("Tick with no game loaded does not crash") {
        const ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        // Should be a no-op
        s->Tick();
        s->Tick();

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("Tick with game loaded does not crash") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        s->Tick();

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── Component registration (Phase 17, Step 2) ──────────────────────────────
// game.dll registers its components (game.Health, …) from Init; ScriptingModule
// must remove them every time it frees the DLL. A missed unregister leaves
// ComponentInfo pointers into an unloaded DLL — these tests read through
// every remaining entry after each step, so that would crash here.

namespace {

    uint32_t CountOwned(const ComponentRegistry& registry, const ComponentOwner owner) {
        uint32_t count = 0;
        for (uint32_t i = 0; i < registry.Count(); ++i) {
            if (registry.OwnerAt(i) == owner) ++count;
        }
        return count;
    }

    // Reads every entry's name and fields — touches game.dll's memory for
    // game-owned entries, so a dangling one faults
    void TouchAllEntries(const ComponentRegistry& registry) {
        for (uint32_t i = 0; i < registry.Count(); ++i) {
            const ComponentInfo* info = registry.At(i);
            REQUIRE(info != nullptr);
            CHECK(std::strlen(info->name) > 0);
            for (uint32_t f = 0; f < info->fieldCount; ++f) CHECK(std::strlen(info->fields[f].name) > 0);
        }
    }

    void ConstructNothing(void*) {}

    // An engine-owned entry that must survive every game load / reload / unload
    ComponentInfo EngineInfo() {
        ComponentInfo info;
        info.name      = "nox.TestEngineComponent";
        info.id        = HashComponentName(info.name);
        info.size      = 4;
        info.alignment = 4;
        info.construct = &ConstructNothing;
        return info;
    }

} // namespace

TEST_SUITE("Scripting - component registration") {
    TEST_CASE("LoadGame registers game.dll's components as Game-owned") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        ComponentRegistry registry;
        GameContext context;
        context.components = &registry;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));

        const ComponentInfo* health = registry.Find("game.Health");
        REQUIRE(health != nullptr);
        CHECK(registry.OwnerAt(0) == ComponentOwner::Game);
        CHECK(health->fieldCount == 3);
        CHECK(FindField(*health, "max") != nullptr);
        CHECK(CountOwned(registry, ComponentOwner::Engine) == 0);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("ReloadGame replaces the game's components instead of duplicating them") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        ComponentRegistry registry;
        GameContext context;
        context.components = &registry;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));

        const uint32_t gameCount = CountOwned(registry, ComponentOwner::Game);
        REQUIRE(gameCount > 0);

        auto reloads = 0;
        s->SetReloadCallback([](void* ud) { ++*static_cast<int*>(ud); }, &reloads);

        for (auto i = 0; i < 3; ++i) {
            CAPTURE(i);
            s->ReloadGame();
            REQUIRE(s->GetGame() != nullptr);
            CHECK(CountOwned(registry, ComponentOwner::Game) == gameCount);
            TouchAllEntries(registry); // all entries point into the NEW game.dll
            CHECK(registry.Find("game.Health") != nullptr);
        }
        CHECK(reloads == 3);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("The before-unload callback runs once per reload, while the old game's components are registered") {
        // Phase 17, Step 6: the editor snapshots game components in this
        // callback, so they must still be registered and described then
        ScriptingFixture f;
        REQUIRE(f.Valid());

        ComponentRegistry registry;
        GameContext context;
        context.components = &registry;

        struct Probe {
            ComponentRegistry* registry      = nullptr;
            int                calls         = 0;
            int                healthPresent = 0; // calls that saw game.Health registered
            int                reloadsBefore = 0; // reload callbacks already fired at that point
            int                reloads       = 0;
        } probe;
        probe.registry = &registry;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        s->SetBeforeUnloadCallback([](void* ud) {
            auto* p = static_cast<Probe*>(ud);
            ++p->calls;
            if (p->registry->Find("game.Health")) ++p->healthPresent;
            p->reloadsBefore = p->reloads;
        }, &probe);
        s->SetReloadCallback([](void* ud) { ++static_cast<Probe*>(ud)->reloads; }, &probe);

        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));
        CHECK(probe.calls == 0); // a first load has nothing to unload

        s->ReloadGame();
        CHECK(probe.calls == 1);
        CHECK(probe.healthPresent == 1);
        CHECK(probe.reloadsBefore == 0); // before, not after, the reload completed
        CHECK(probe.reloads == 1);

        s->ReloadGame();
        CHECK(probe.calls == 2);
        CHECK(probe.healthPresent == 2);

        s->UnloadGame();
        CHECK(probe.calls == 2); // not a reload

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("UnloadGame and Shutdown remove the game's components and keep the engine's") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        ComponentRegistry registry;
        const ComponentInfo engineInfo = EngineInfo();
        REQUIRE(registry.Register(&engineInfo, ComponentOwner::Engine) == RegisterResult::Ok);

        GameContext context;
        context.components = &registry;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();

        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));
        CHECK(CountOwned(registry, ComponentOwner::Game) > 0);
        CHECK(registry.At(0) == &engineInfo); // engine entry stays first

        s->UnloadGame();
        CHECK(CountOwned(registry, ComponentOwner::Game) == 0);
        CHECK(registry.Find("game.Health") == nullptr);
        CHECK(registry.Count() == 1);
        CHECK(registry.Find(engineInfo.id) == &engineInfo);

        // Load again, then let Shutdown do the unloading
        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));
        CHECK(registry.Find("game.Health") != nullptr);
        s->Shutdown();
        CHECK(CountOwned(registry, ComponentOwner::Game) == 0);
        CHECK(registry.Count() == 1);

        f.mod.Destroy(s);
    }

    TEST_CASE("A reload that can't stage the new DLL keeps the running game's components") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        ComponentRegistry registry;
        GameContext context;
        context.components = &registry;

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), context));
        const uint32_t gameCount = CountOwned(registry, ComponentOwner::Game);

        // Same lock as the "isn't ready" suite: CopyFile fails, the old game runs on
        HANDLE lock = CreateFileA(GameDllPath().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        REQUIRE(lock != INVALID_HANDLE_VALUE);
        s->ReloadGame();
        CHECK(CountOwned(registry, ComponentOwner::Game) == gameCount);
        TouchAllEntries(registry);

        CloseHandle(lock);
        Sleep(400);
        s->Tick(); // the retry completes the reload
        CHECK(CountOwned(registry, ComponentOwner::Game) == gameCount);
        TouchAllEntries(registry);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("A game without a component registry still loads, reloads and unloads") {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{})); // components == nullptr
        s->ReloadGame();
        CHECK(s->GetGame() != nullptr);
        s->UnloadGame();
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }
}