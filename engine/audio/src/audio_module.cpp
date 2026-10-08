// Miniaudio implementation — must be in exactly one translation unit
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio_config.hpp"

#include "audio_module.hpp"

#include <Windows.h> // GetEnvironmentVariableA / SetEnvironmentVariableA (miniaudio includes it too)

#include <ranges>

namespace {

// NOX_AUDIO_SILENT=1 (environment): start without an output device, without
// trying one first. A failed device init (no backend, error -203) leaks
// handles inside the audio stack each time it is tried, so:
//   - CI sets it: its runners have no sound device
//   - the first failure in a process sets it, so later Inits in the same
//     process (an EngineHost boot soak, a reloaded engine.audio.dll) don't
//     try again
constexpr const char* kSilentVariable = "NOX_AUDIO_SILENT";

bool SilentRequested() {
    char value[8] = {};
    return GetEnvironmentVariableA(kSilentVariable, value, sizeof(value)) > 0 && value[0] == '1';
}

} // namespace


// ── IModule ────────────────────────────────────────────────────────────────

void AudioModule::Shutdown() {
    if (!m_initialised) return;

    // Stop and destroy all live instances
    for (const auto& instance: m_instances | std::views::values) {
        if (instance->soundInitialised) {
            ma_sound_stop(&instance->sound);
            ma_sound_uninit(&instance->sound);
            instance->soundInitialised = false;
        }
        delete instance;
    }
    m_instances.clear();
    m_assets.clear();

    ma_engine_uninit(&m_engine);
    m_initialised = false;
    m_silent      = false;
}

bool AudioModule::Init(const float masterVolume) {
    ma_engine_config config = ma_engine_config_init();
    config.listenerCount = 1;

    const bool silentRequested = SilentRequested();
    ma_result  result          = MA_NO_DEVICE;
    if (!silentRequested) result = ma_engine_init(&config, &m_engine);

    if (result != MA_SUCCESS) {
        // No backend / no device (e.g. a CI runner): run silent instead of
        // failing the whole engine. noDevice needs an explicit format.
        if (silentRequested) {
            printf("Audio: %s=1 - running silent\n", kSilentVariable);
        } else {
            printf("Audio: no output device (error %d) - running silent\n", result);
            SetEnvironmentVariableA(kSilentVariable, "1"); // don't try (and leak) again in this process
        }

        m_engine             = {};
        config               = ma_engine_config_init();
        config.listenerCount = 1;
        config.noDevice      = MA_TRUE;
        config.channels      = 2;
        config.sampleRate    = 48000;

        result = ma_engine_init(&config, &m_engine);
        if (result != MA_SUCCESS) {
            printf("Audio: failed to initialise engine (error %d)\n", result);
            m_engine = {};
            return false;
        }
        m_silent = true;
    }

    ma_engine_set_volume(&m_engine, masterVolume);
    m_initialised = true;

    if (!m_silent) printf("Audio: initialised (master volume %.2f)\n", masterVolume);
    return true;
}

void AudioModule::Update() {
    if (!m_initialised) return;
    PurgeFinishedInstances();
}

SoundAssetID AudioModule::LoadAsset(const char* path) {
    if (!m_initialised) return INVALID_SOUND_ASSET; // m_engine isn't valid
    if (!path || path[0] == '\0') {
        printf("Audio: LoadAsset called with empty path\n");
        return INVALID_SOUND_ASSET;
    }

    // Verify the file is reachable before registering it
    // We do this by briefly init-ing a sound in decode mode and immediately
    // uninit-ing it — miniaudio will fail fast if the file doesn't exist
    ma_sound probe = {};
    const ma_result result = ma_sound_init_from_file(&m_engine, path,
                                                     MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr,
                                                     nullptr, &probe);

    if (result != MA_SUCCESS) {
        printf("Audio: LoadAsset failed for '%s' (error %d)\n", path, result);
        return INVALID_SOUND_ASSET;
    }
    ma_sound_uninit(&probe);

    Asset asset;
    strncpy_s(asset.path, sizeof(asset.path), path, _TRUNCATE);

    const SoundAssetID id = m_nextAssetID++;
    m_assets[id] = asset;

    printf("Audio: loaded asset %u — %s\n", id, path);
    return id;
}

void AudioModule::UnloadAsset(const SoundAssetID id) {
    const auto it = m_assets.find(id);
    if (it == m_assets.end()) return;

    // Stop any instances using this asset
    for (const auto& instance: m_instances | std::views::values) {
        if (instance->assetID == id) {
            ma_sound_stop(&instance->sound);
            if (instance->soundInitialised) {
                ma_sound_uninit(&instance->sound);
                instance->soundInitialised = false;
            }
            instance->finished = true;
        }
    }

    PurgeFinishedInstances();
    m_assets.erase(it);
}

SoundID AudioModule::PlaySound(const SoundAssetID assetID, const vec3& position, const float volume, const bool loop) {
    if (!m_initialised) return INVALID_SOUND;
    if (m_silent) return INVALID_SOUND; // nothing plays, and nothing would ever finish it

    const auto it = m_assets.find(assetID);
    if (it == m_assets.end()) {
        printf("Audio: PlaySound called with invalid asset %u\n", assetID);
        return INVALID_SOUND;
    }

    auto* instance = new Instance();
    instance->assetID = assetID;

    // MA_SOUND_FLAG_DECODE streams from disk decoded into memory — good for
    // short SFX. For long music tracks you'd use MA_SOUND_FLAG_STREAM instead.
    const ma_result result = ma_sound_init_from_file(&m_engine, it->second.path, MA_SOUND_FLAG_DECODE, nullptr, nullptr,
                                                     &instance->sound);

    if (result != MA_SUCCESS) {
        printf("Audio: PlaySound failed to init sound from '%s' (error %d)\n", it->second.path, result);
        delete instance;
        return INVALID_SOUND;
    }

    instance->soundInitialised = true;

    ma_sound_set_position(&instance->sound, position.x, position.y, position.z);
    ma_sound_set_volume(&instance->sound, volume);
    ma_sound_set_looping(&instance->sound, loop ? MA_TRUE : MA_FALSE);
    ma_sound_start(&instance->sound);

    const SoundID id = m_nextSoundID++;
    m_instances[id] = instance;
    return id;
}

void AudioModule::StopSound(const SoundID id) {
    if (id == INVALID_SOUND) return;

    const auto it = m_instances.find(id);
    if (it == m_instances.end()) return;

    ma_sound_stop(&it->second->sound);
    if (it->second->soundInitialised) {
        ma_sound_uninit(&it->second->sound);
        it->second->soundInitialised = false;
    }
    delete it->second;
    m_instances.erase(it);
}

void AudioModule::SetSoundPosition(const SoundID id, const vec3& position) {
    const auto it = m_instances.find(id);
    if (it == m_instances.end()) return;
    if (it->second->finished) return;

    ma_sound_set_position(&it->second->sound, position.x, position.y, position.z);
}

void AudioModule::SetListenerTransform(const vec3& position, const vec3& forward, const vec3& up) {
    if (!m_initialised) return;

    ma_engine_listener_set_position(&m_engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&m_engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&m_engine, 0, up.x, up.y, up.z);
}

void AudioModule::SetMasterVolume(const float volume) {
    if (!m_initialised) return;
    ma_engine_set_volume(&m_engine, volume);
}

// ── Helpers ────────────────────────────────────────────────────────────────

void AudioModule::PurgeFinishedInstances() {
    for (auto it = m_instances.begin(); it != m_instances.end();) {
        Instance* instance = it->second;

        // ma_sound_at_end returns true once a non-looping sound finishes
        if (instance->finished || (!ma_sound_is_looping(&instance->sound) && ma_sound_at_end(&instance->sound))) {
            if (instance->soundInitialised) {
                ma_sound_uninit(&instance->sound);
                instance->soundInitialised = false;
            }
            delete instance;
            it = m_instances.erase(it);
        }
        else { ++it; }
    }
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IAudio* CreateAudio() { return new AudioModule(); }

extern "C" __declspec(dllexport) void DestroyAudio(const IAudio* a) { delete a; }