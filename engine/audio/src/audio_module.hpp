#pragma once

#include "i_audio.hpp"
#include "miniaudio_config.hpp"

#include <unordered_map>

// ── AudioModule ────────────────────────────────────────────────────────────

class AudioModule : public IAudio {
public:
    // IModule
    bool Init() override { return false; }
    void Shutdown() override;

    // IAudio
    bool Init(float masterVolume) override;
    void Update() override;
    SoundAssetID LoadAsset(const char* path) override;
    void UnloadAsset(SoundAssetID id) override;

    SoundID PlaySound(SoundAssetID assetID, const vec3& position, float volume, bool loop) override;
    void StopSound(SoundID id) override;
    void SetSoundPosition(SoundID id, const vec3& position) override;

    void SetListenerTransform(const vec3& position, const vec3& forward, const vec3& up) override;
    void SetMasterVolume(float volume) override;

private:
    // ── Miniaudio state ────────────────────────────────────────────────────
    ma_engine m_engine = {};
    bool      m_initialised = false;

    // ── Asset tracking ─────────────────────────────────────────────────────
    // We store the file path per asset so instances can be initialised
    // from the path (miniaudio copies the file data per ma_sound instance).
    struct Asset
    {
        char path[512] = {};
    };

    uint32_t                              m_nextAssetID = 0;
    std::unordered_map<SoundAssetID, Asset> m_assets;

    // ── Instance tracking ──────────────────────────────────────────────────
    struct Instance
    {
        ma_sound     sound    = {};
        SoundAssetID assetID  = INVALID_SOUND_ASSET;
        bool         finished = false;
    };

    uint32_t                                 m_nextSoundID = 0;
    std::unordered_map<SoundID, Instance*>   m_instances;

    // ── Helpers ────────────────────────────────────────────────────────────
    void PurgeFinishedInstances();

    static ma_vec3f ToMA(const vec3& v) { return { v.x, v.y, v.z }; }

};
