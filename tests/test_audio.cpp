#include <doctest/doctest.h>
#include "i_audio.hpp"
#include "module_loader.hpp"

// ── Fixture ────────────────────────────────────────────────────────────────

struct AudioFixture {
    ScopedModule<IAudio> mod;
    bool deviceAvailable = false;

    AudioFixture() {
        if (!mod.Load("engine.audio.dll", "CreateAudio", "DestroyAudio")) return;

        // Check once whether an audio device is available
        IAudio* probe = mod.Create();
        deviceAvailable = probe && probe->Init(1.f);
        if (probe) {
            probe->Shutdown();
            mod.Destroy(probe);
        }
    }

    [[nodiscard]] bool Valid() const { return mod.Valid(); }

    // Returns a fully initialized module, or nullptr if no device is available
    [[nodiscard]] IAudio* Make() const {
        if (!mod.Valid() || !deviceAvailable) return nullptr;
        IAudio* a = mod.Create();
        if (a) a->Init(1.f);
        return a;
    }
};

// ── DLL boundary ───────────────────────────────────────────────────────────

TEST_SUITE("Audio - DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));
    }

    TEST_CASE("CreateAudio returns a non-null pointer") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));
        IAudio* a = f.Create();
        CHECK(a != nullptr);
        f.Destroy(a);
    }

    TEST_CASE("Init with valid volume succeeds") {
        AudioFixture f;
        REQUIRE(f.Valid());
        if (!f.deviceAvailable) { return; }
        IAudio* a = f.mod.Create();
        REQUIRE(a != nullptr);
        CHECK(a->Init(1.f));
        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("Shutdown without Init does not crash") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));
        IAudio* a = f.Create();
        REQUIRE(a != nullptr);
        a->Shutdown();
        f.Destroy(a);
    }

    TEST_CASE("Shutdown called twice does not crash") {
        AudioFixture f;
        REQUIRE(f.Valid());
        if (!f.deviceAvailable) { return; }
        IAudio* a = f.mod.Create();
        REQUIRE(a != nullptr);
        REQUIRE(a->Init(1.f));
        a->Shutdown();
        a->Shutdown(); // second call must be a safe no-op — m_initialised guards it
        f.mod.Destroy(a);
    }
}

// ── Asset management ───────────────────────────────────────────────────────

TEST_SUITE("Audio - asset management") {
    TEST_CASE("LoadAsset with null path returns INVALID_SOUND_ASSET") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        const SoundAssetID id = a->LoadAsset(nullptr);
        CHECK(id == INVALID_SOUND_ASSET);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("LoadAsset with non-existent file returns INVALID_SOUND_ASSET") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        const SoundAssetID id = a->LoadAsset("does_not_exist.wav");
        CHECK(id == INVALID_SOUND_ASSET);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("UnloadAsset with INVALID_SOUND_ASSET does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->UnloadAsset(INVALID_SOUND_ASSET);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("UnloadAsset on already-unloaded ID does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->UnloadAsset(42);
        a->UnloadAsset(42);

        a->Shutdown();
        f.mod.Destroy(a);
    }
}

// ── Sound instances ────────────────────────────────────────────────────────

TEST_SUITE("Audio - sound instances") {
    TEST_CASE("PlaySound with INVALID_SOUND_ASSET returns INVALID_SOUND") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        const SoundID id = a->PlaySound(INVALID_SOUND_ASSET, {0.f, 0.f, 0.f});
        CHECK(id == INVALID_SOUND);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("StopSound with INVALID_SOUND does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->StopSound(INVALID_SOUND);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("StopSound on already-stopped ID does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->StopSound(42);
        a->StopSound(42);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("SetSoundPosition with INVALID_SOUND does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetSoundPosition(INVALID_SOUND, {1.f, 2.f, 3.f});

        a->Shutdown();
        f.mod.Destroy(a);
    }
}

// ── Listener ───────────────────────────────────────────────────────────────

TEST_SUITE("Audio - listener") {
    TEST_CASE("SetListenerTransform does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetListenerTransform({0.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("SetListenerTransform can be called multiple times") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        for (auto i = 0; i < 10; ++i) a->SetListenerTransform({static_cast<float>(i), 0.f, 0.f}, {0.f, 0.f, -1.f},
                                                              {0.f, 1.f, 0.f});

        a->Shutdown();
        f.mod.Destroy(a);
    }
}

// ── Volume ─────────────────────────────────────────────────────────────────

TEST_SUITE("Audio - volume") {
    TEST_CASE("SetMasterVolume with valid values does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        a->SetMasterVolume(0.f);
        a->SetMasterVolume(0.5f);
        a->SetMasterVolume(1.f);

        a->Shutdown();
        f.mod.Destroy(a);
    }

    TEST_CASE("SetMasterVolume before Init does not crash") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));
        IAudio* a = f.Create();
        REQUIRE(a != nullptr);

        // Safe no-op - m_initialised guards the call
        a->SetMasterVolume(0.5f);

        f.Destroy(a);
    }
}

// ── Update ─────────────────────────────────────────────────────────────────

TEST_SUITE("Audio - Update") {
    TEST_CASE("Update without Init does not crash") {
        ScopedModule<IAudio> f;
        REQUIRE(f.Load("engine.audio.dll", "CreateAudio", "DestroyAudio"));
        IAudio* a = f.Create();
        REQUIRE(a != nullptr);

        a->Update();
        a->Update();

        f.Destroy(a);
    }

    TEST_CASE("Update with no sounds playing does not crash") {
        const AudioFixture f;
        IAudio* a = f.Make();
        if (!a) { return; }

        for (auto i = 0; i < 10; ++i) a->Update();

        a->Shutdown();
        f.mod.Destroy(a);
    }
}
