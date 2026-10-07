#pragma once

#include "i_audio.hpp"
#include "miniaudio_config.hpp"

#include <unordered_map>

// ── AudioModule ────────────────────────────────────────────────────────────
// No output device (a CI runner, a PC with no sound card or every device
// disabled) is not an error: Init falls back to a silent engine, so the game
// still starts. In silent mode assets still load (the file is checked) and
// PlaySound returns INVALID_SOUND — nothing would ever advance the sound, so
// it would never finish.

class AudioModule : public IAudio {
public:
    // IModule
    void Shutdown() override;

    // IAudio
    bool Init(float masterVolume) override;
    void Update() override;
    SoundAssetID LoadAsset(const char* path) override;
    void UnloadAsset(SoundAssetID id) override;

    SoundID PlaySound(SoundAssetID assetID, const vec3& position, float volume = 1.0f, bool loop = false) override;
    void StopSound(SoundID id) override;
    void SetSoundPosition(SoundID id, const vec3& position) override;

    void SetListenerTransform(const vec3& position, const vec3& forward, const vec3& up) override;
    void SetMasterVolume(float volume) override;

private:
    // ── Miniaudio state ────────────────────────────────────────────────────
    ma_engine m_engine = {};
    bool m_initialised = false;
    bool m_silent      = false; // initialised without an output device

    // ── Asset tracking ─────────────────────────────────────────────────────
    // We store the file path per asset so instances can be initialized
    // from the path (miniaudio copies the file data per ma_sound instance).
    struct Asset {
        char path[512] = {};
    };

    uint32_t m_nextAssetID = 0;
    std::unordered_map<SoundAssetID, Asset> m_assets;

    // ── Instance tracking ──────────────────────────────────────────────────
    struct Instance {
        ma_sound sound = {};
        SoundAssetID assetID = INVALID_SOUND_ASSET;
        bool finished = false; // true once playback ends or asset is unloaded
        bool soundInitialised = false; // true while ma_sound is live — guards uninit
    };

    uint32_t m_nextSoundID = 0;
    std::unordered_map<SoundID, Instance*> m_instances;

    // ── Helpers ────────────────────────────────────────────────────────────
    void PurgeFinishedInstances();

    static ma_vec3f ToMA(const vec3& v) { return {v.x, v.y, v.z}; }
};
