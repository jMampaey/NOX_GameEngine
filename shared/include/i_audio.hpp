#pragma once

#include "i_module.hpp"
#include "types.hpp"

// ── SoundAssetID ───────────────────────────────────────────────────────────
// Identifies a loaded audio file. Shared across multiple simultaneous plays.
// Load once, play many times.
using SoundAssetID = uint32_t;
constexpr SoundAssetID INVALID_SOUND_ASSET = UINT32_MAX;

// ── SoundID ────────────────────────────────────────────────────────────────
// Identifies a single playing instance of a sound asset.
// Returned by PlaySound — use it to stop or reposition the sound.
// The engine owns the instance lifetime; it is cleaned up when the sound
// finishes or when StopSound is called.
using SoundID = uint32_t;
constexpr SoundID INVALID_SOUND = UINT32_MAX;

// ── IAudio ─────────────────────────────────────────────────────────────────
struct IAudio : IModule {
    // IModule::Init is hidden - use the parameterised overload below
    bool Init() override { return false; }

    // Initialise the audio engine and open the default output device
    virtual bool Init(float masterVolume) = 0;

    // Call once per frame to pump miniaudio internals and clean up finished sound instances
    virtual void Update() = 0;

    // Load and audio file from disk. The asset is kept in memory untill UnloadAsset is called. Returns
    // INVALID_SOUND_ASSET on failure. Supported formats: WAV, MP3, FLAC, OGG (via miniaudio).
    virtual SoundAssetID LoadAsset(const char* path) = 0;

    // Unload a previously loaded asset. Any instances still playing from this asset
    // will be stopped first.
    virtual void UnloadAsset(SoundAssetID) = 0;

    // Spawn a new playing instance of an asset at a world position. Volume is in [0,1].
    // Returns INVALID_SOUND on failure. The instance is automatically cleaned up
    // when playback finishes.
    virtual SoundID PlaySound(SoundAssetID, const vec3& position, float volume = 1.0f, bool loop = false) = 0;

    // Stop a playing sound instance and release it immediately.
    // Safe to call with INVALID_SOUND or an already-finished instance
    virtual void StopSound(SoundID id) = 0;

    // Reposition a playing sound in world space.
    // No-op if te sound has already finished.
    virtual void SetSoundPosition(SoundID id, const vec3& position) = 0;

    // Update the listener (camera/player) transform for 3D spatialization.
    // Forward and up should be unit vectors
    virtual void SetListenerTransform(const vec3& position, const vec3& forward, const vec3& up) = 0;

    // Set the master output volume in [0,1].
    virtual void SetMasterVolume(float volume) = 0;
};
