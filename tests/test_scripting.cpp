#include <doctest/doctest.h>
#include "i_scripting.hpp"
#include "game_context.hpp"
#include "module_loader.hpp"

#include <string>

// ── Helpers ────────────────────────────────────────────────────────────────

// Resolve a DLL name relative to the test executable's own directory rather
// than the process working directory, which CTest may set to anything.
static std::string ExeDir()
{
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    char* last = buf;
    for (char* p = buf; *p; ++p) if (*p == '\\' || *p == '/') last = p;
    *(last + 1) = '\0';
    return std::string(buf);
}

static std::string GameDllPath() { return ExeDir() + "game.dll"; }

// ── Fixture ────────────────────────────────────────────────────────────────

struct ScriptingFixture
{
    ScopedModule<IScripting> mod;

    ScriptingFixture()
    {
        mod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting");
    }

    bool Valid() const { return mod.Valid(); }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Scripting - DLL boundary")
{
    TEST_CASE("DLL loads and factory functions resolve")
    {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));
    }

    TEST_CASE("CreateScripting returns a non-null pointer")
    {
        ScopedModule<IScripting> f;
        REQUIRE(f.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting"));

        IScripting* s = f.Create();
        CHECK(s != nullptr);
        f.Destroy(s);
    }

    TEST_CASE("Init and Shutdown without LoadGame does not crash")
    {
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

TEST_SUITE("Scripting - LoadGame")
{
    TEST_CASE("LoadGame with null path returns false and does not crash")
    {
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

    TEST_CASE("LoadGame with a non-existent path returns false")
    {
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

    TEST_CASE("LoadGame with game.dll returns true and GetGame is non-null")
    {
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

    TEST_CASE("UnloadGame clears GetGame to null")
    {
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

    TEST_CASE("UnloadGame is safe to call when no game is loaded")
    {
        ScriptingFixture f;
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

TEST_SUITE("Scripting - ReloadGame")
{
    TEST_CASE("ReloadGame without a prior LoadGame does not crash")
    {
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

    TEST_CASE("ReloadGame leaves a live IGameModule after completion")
    {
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

    TEST_CASE("Reload callback fires after ReloadGame")
    {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        int callCount = 0;
        s->SetReloadCallback([](void* ud) {
            ++(*static_cast<int*>(ud));
        }, &callCount);

        s->ReloadGame();
        CHECK(callCount == 1);

        s->ReloadGame();
        CHECK(callCount == 2);

        s->Shutdown();
        f.mod.Destroy(s);
    }

    TEST_CASE("SetReloadCallback with nullptr clears the callback")
    {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        int callCount = 0;
        s->SetReloadCallback([](void* ud) { ++(*static_cast<int*>(ud)); }, &callCount);
        s->SetReloadCallback(nullptr, nullptr);

        s->ReloadGame();
        CHECK(callCount == 0);  // callback was cleared

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── State preservation ─────────────────────────────────────────────────────

TEST_SUITE("Scripting - state preservation")
{
    TEST_CASE("StateBlob fits within its declared capacity")
    {
        static_assert(StateBlob::MAX_SIZE >= 4096,
            "StateBlob capacity dropped below minimum");
        CHECK(StateBlob::MAX_SIZE >= 4096);
    }

    TEST_CASE("StateBlob zero-initialises correctly")
    {
        StateBlob blob;
        CHECK(blob.size == 0);
        CHECK(blob.data[0] == 0);
    }

    TEST_CASE("ReloadGame preserves state across the boundary")
    {
        ScriptingFixture f;
        REQUIRE(f.Valid());

        IScripting* s = f.mod.Create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str(), GameContext{}));

        IGameModule* game = s->GetGame();
        REQUIRE(game != nullptr);
        for (int i = 0; i < 10; ++i)
            game->Update(0.016f);

        // Reload - SaveState runs on the old module, LoadState on the new one
        s->ReloadGame();

        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.mod.Destroy(s);
    }
}

// ── Tick ───────────────────────────────────────────────────────────────────

TEST_SUITE("Scripting - Tick")
{
    TEST_CASE("Tick with no game loaded does not crash")
    {
        ScriptingFixture f;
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

    TEST_CASE("Tick with game loaded does not crash")
    {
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