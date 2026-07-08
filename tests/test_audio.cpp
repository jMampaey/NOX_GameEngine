#include <doctest/doctest.h>
#include "i_audio.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// ── Fixture ────────────────────────────────────────────────────────────────

struct AudioFixture {
    using FnCreate = IAudio*(*)();
    using FnDestroy = void(*)(IAudio*);

    HMODULE lib = nullptr;
    FnCreate create = nullptr;
    FnDestroy destroy = nullptr;
    bool valid = false;
    bool deviceAvailable = false;

    AudioFixture() {
        lib = LoadLibraryA("engine.audio.dll");
        if (!lib) return;
        create = reinterpret_cast<FnCreate>(GetProcAddress(lib, "CreateAudio"));
        destroy = reinterpret_cast<FnDestroy>(GetProcAddress(lib, "DestroyAudio"));
        valid = create && destroy;

        // Check once whether an audio device is available
        if (valid) {
            IAudio* probe = create();
            deviceAvailable = probe && probe->Init(1.f);
            if (probe) {
                probe->Shutdown();
                destroy(probe);
            }
        }
    }

    ~AudioFixture() { if (lib) FreeLibrary(lib); }

    // Returns a fully initialised module, or nullptr if no device is available
    IAudio* Make() {
        if (!valid || !deviceAvailable) return nullptr;
        IAudio* a = create();
        if (a) a->Init(1.f);
        return a;
    }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Audio — DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        AudioFixture f;
        CHECK(f.lib != nullptr);
        CHECK(f.create != nullptr);
        CHECK(f.destroy != nullptr);
    }

    TEST_CASE("CreateAudio returns a non-null pointer") {
        AudioFixture f;
        REQUIRE(f.valid);
        IAudio* a = f.create();
        CHECK(a != nullptr);
        f.destroy(a);
    }

    TEST_CASE("Init with valid volume succeeds") {
        AudioFixture f;
        REQUIRE(f.valid);
        if (!f.deviceAvailable) { return; }
        IAudio* a = f.create();
        REQUIRE(a != nullptr);
        CHECK(a->Init(1.f));
        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("Shutdown without Init does not crash") {
        AudioFixture f;
        REQUIRE(f.valid);
        IAudio* a = f.create();
        REQUIRE(a != nullptr);
        a->Shutdown();
        f.destroy(a);
    }
}

// ── Asset management ───────────────────────────────────────────────────────

TEST_SUITE("Audio — asset management") {
    TEST_CASE("LoadAsset with null path returns INVALID_SOUND_ASSET") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        SoundAssetID id = a->LoadAsset(nullptr);
        CHECK(id == INVALID_SOUND_ASSET);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("LoadAsset with non-existent file returns INVALID_SOUND_ASSET") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        SoundAssetID id = a->LoadAsset("does_not_exist.wav");
        CHECK(id == INVALID_SOUND_ASSET);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("UnloadAsset with INVALID_SOUND_ASSET does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->UnloadAsset(INVALID_SOUND_ASSET);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("UnloadAsset on already-unloaded ID does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->UnloadAsset(42);
        a->UnloadAsset(42);

        a->Shutdown();
        f.destroy(a);
    }
}

// ── Sound instances ────────────────────────────────────────────────────────

TEST_SUITE("Audio — sound instances") {
    TEST_CASE("PlaySound with INVALID_SOUND_ASSET returns INVALID_SOUND") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        SoundID id = a->PlaySound(INVALID_SOUND_ASSET, {0.f, 0.f, 0.f});
        CHECK(id == INVALID_SOUND);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("StopSound with INVALID_SOUND does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->StopSound(INVALID_SOUND);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("StopSound on already-stopped ID does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->StopSound(42);
        a->StopSound(42);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("SetSoundPosition with INVALID_SOUND does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetSoundPosition(INVALID_SOUND, {1.f, 2.f, 3.f});

        a->Shutdown();
        f.destroy(a);
    }
}

// ── Listener ───────────────────────────────────────────────────────────────

TEST_SUITE("Audio — listener") {
    TEST_CASE("SetListenerTransform does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetListenerTransform({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("SetListenerTransform can be called multiple times") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        for (int i = 0; i < 10; ++i) {
            a->SetListenerTransform({(float) i, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});
        }

        a->Shutdown();
        f.destroy(a);
    }
}

// ── Volume ─────────────────────────────────────────────────────────────────

TEST_SUITE("Audio — volume") {
    TEST_CASE("SetMasterVolume with valid values does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetMasterVolume(0.f);
        a->SetMasterVolume(0.5f);
        a->SetMasterVolume(1.f);

        a->Shutdown();
        f.destroy(a);
    }

    TEST_CASE("SetMasterVolume before Init does not crash") {
        AudioFixture f;
        REQUIRE(f.valid);
        IAudio* a = f.create();
        REQUIRE(a != nullptr);

        // Safe no-op — m_initialised guards the call
        a->SetMasterVolume(0.5f);

        f.destroy(a);
    }
}

// ── Update ─────────────────────────────────────────────────────────────────

TEST_SUITE("Audio — Update") {
    TEST_CASE("Update without Init does not crash") {
        AudioFixture f;
        REQUIRE(f.valid);
        IAudio* a = f.create();
        REQUIRE(a != nullptr);

        a->Update();
        a->Update();

        f.destroy(a);
    }

    TEST_CASE("Update with no sounds playing does not crash") {
        AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        for (int i = 0; i < 10; ++i) a->Update();

        a->Shutdown();
        f.destroy(a);
    }
}
