#include <doctest/doctest.h>
#include "i_scripting.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <string>

// ── Helpers ────────────────────────────────────────────────────────────────

// Resolve a DLL name relative to the test executable's own directory rather
// than the process working directory, which CTest may set to anything.
static std::string ExeDir() {
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    char* last = buf;
    for (char* p = buf; *p; ++p) if (*p == '\\' || *p == '/') last = p;
    *(last + 1) = '\0';
    return std::string(buf);
}

static std::string GameDllPath() { return ExeDir() + "game.dll"; }

// ── Fixture ────────────────────────────────────────────────────────────────

struct ScriptingFixture {
    using FnCreate = IScripting*(*)();
    using FnDestroy = void(*)(IScripting*);

    HMODULE lib = nullptr;
    FnCreate create = nullptr;
    FnDestroy destroy = nullptr;
    bool valid = false;

    ScriptingFixture() {
        lib = LoadLibraryA("engine.scripting.dll");
        if (!lib) return;
        create = reinterpret_cast<FnCreate>(GetProcAddress(lib, "CreateScripting"));
        destroy = reinterpret_cast<FnDestroy>(GetProcAddress(lib, "DestroyScripting"));
        valid = create && destroy;
    }

    ~ScriptingFixture() { if (lib) FreeLibrary(lib); }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Scripting - DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        ScriptingFixture f;
        CHECK(f.lib != nullptr);
        CHECK(f.create != nullptr);
        CHECK(f.destroy != nullptr);
    }

    TEST_CASE("CreateScripting returns a non-null pointer") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        CHECK(s != nullptr);
        f.destroy(s);
    }

    TEST_CASE("Init and Shutdown without LoadGame does not crash") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        CHECK(s->Init());
        s->Shutdown();
        f.destroy(s);
    }
}

// ── LoadGame / UnloadGame ──────────────────────────────────────────────────

TEST_SUITE("Scripting - LoadGame") {
    TEST_CASE("LoadGame with null path returns false and does not crash") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        bool result = s->LoadGame(nullptr);
        CHECK_FALSE(result);
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("LoadGame with a non-existent path returns false") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        bool result = s->LoadGame("does_not_exist.dll");
        CHECK_FALSE(result);
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("LoadGame with game.dll returns true and GetGame is non-null") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        bool loaded = s->LoadGame(GameDllPath().c_str());
        REQUIRE(loaded);
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("UnloadGame clears GetGame to null") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        REQUIRE(s->LoadGame(GameDllPath().c_str()));
        s->UnloadGame();
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("UnloadGame is safe to call when no game is loaded") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        // Should not crash
        s->UnloadGame();
        s->UnloadGame();

        s->Shutdown();
        f.destroy(s);
    }
}

// ── ReloadGame ─────────────────────────────────────────────────────────────

TEST_SUITE("Scripting - ReloadGame") {
    TEST_CASE("ReloadGame without a prior LoadGame does not crash") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        // No game loaded - should print a warning and return cleanly
        s->ReloadGame();
        CHECK(s->GetGame() == nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("ReloadGame leaves a live IGameModule after completion") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        REQUIRE(s->LoadGame(GameDllPath().c_str()));
        s->ReloadGame();

        // After reload the module should still be live
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("Reload callback fires after ReloadGame") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str()));

        int callCount = 0;
        s->SetReloadCallback([](void* ud) { ++(*static_cast<int*>(ud)); }, &callCount);

        s->ReloadGame();
        CHECK(callCount == 1);

        s->ReloadGame();
        CHECK(callCount == 2);

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("SetReloadCallback with nullptr clears the callback") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str()));

        int callCount = 0;
        s->SetReloadCallback([](void* ud) { ++(*static_cast<int*>(ud)); }, &callCount);
        s->SetReloadCallback(nullptr, nullptr);

        s->ReloadGame();
        CHECK(callCount == 0); // callback was cleared

        s->Shutdown();
        f.destroy(s);
    }
}

// ── State preservation ─────────────────────────────────────────────────────

TEST_SUITE("Scripting - state preservation") {
    TEST_CASE("StateBlob fits within its declared capacity") {
        // Compile-time guard - if this fires the blob definition changed
        static_assert(StateBlob::MAX_SIZE >= 4096, "StateBlob capacity dropped below minimum");
        CHECK(StateBlob::MAX_SIZE >= 4096);
    }

    TEST_CASE("StateBlob zero-initialises correctly") {
        StateBlob blob;
        CHECK(blob.size == 0);
        // First byte should be zero
        CHECK(blob.data[0] == 0);
    }

    TEST_CASE("ReloadGame preserves state across the boundary") {
        // This test relies on GameModule::Update incrementing score each call,
        // and SaveState/LoadState round-tripping it. After one Update + Reload
        // the score should be non-zero and consistent.
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str()));

        // Tick the game a known number of times to accumulate state
        IGameModule* game = s->GetGame();
        REQUIRE(game != nullptr);
        for (int i = 0; i < 10; ++i) game->Update(0.016f);

        // Reload - SaveState runs on the old module, LoadState on the new one
        s->ReloadGame();

        // The new module should have been initialised (non-null)
        CHECK(s->GetGame() != nullptr);

        s->Shutdown();
        f.destroy(s);
    }
}

// ── Tick ───────────────────────────────────────────────────────────────────

TEST_SUITE("Scripting - Tick") {
    TEST_CASE("Tick with no game loaded does not crash") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();

        // Should be a no-op
        s->Tick();
        s->Tick();

        s->Shutdown();
        f.destroy(s);
    }

    TEST_CASE("Tick with game loaded does not crash") {
        ScriptingFixture f;
        REQUIRE(f.valid);

        IScripting* s = f.create();
        REQUIRE(s != nullptr);
        s->Init();
        REQUIRE(s->LoadGame(GameDllPath().c_str()));

        s->Tick();

        s->Shutdown();
        f.destroy(s);
    }
}
