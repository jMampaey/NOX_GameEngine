#pragma once

#include "i_module.hpp"
#include "types.hpp"

/// @file
/// Audio module interface (engine.audio, built on miniaudio).

/// Identifies a loaded audio file.
///
/// One asset can be played many times at once: load once, play many times.
/// @see IAudio::LoadAsset, IAudio::PlaySound
using SoundAssetID = uint32_t;

/// Returned by IAudio::LoadAsset when loading fails.
constexpr auto INVALID_SOUND_ASSET = UINT32_MAX;

/// Identifies a single playing instance of a sound asset.
///
/// Returned by IAudio::PlaySound; use it to stop or move the sound. The engine
/// owns the instance lifetime: it is cleaned up when the sound finishes or
/// when IAudio::StopSound is called.
using SoundID = uint32_t;

/// Returned by IAudio::PlaySound when playback could not start.
constexpr auto INVALID_SOUND = UINT32_MAX;

/// Audio playback with 3D spatialisation.
///
/// Implemented by engine.audio. Assets are loaded once (SoundAssetID) and
/// played as any number of independent instances (SoundID).
struct IAudio : IModule {
    /// Initialises the audio engine and opens the default output device.
    /// @param masterVolume Initial master volume in [0, 1].
    /// @return False if the audio engine or output device could not be started.
    virtual bool Init(float masterVolume) = 0;

    /// Pumps miniaudio internals and cleans up finished sound instances.
    /// Call once per frame.
    virtual void Update() = 0;

    /// Loads an audio file from disk and keeps it in memory until UnloadAsset().
    ///
    /// Supported formats: WAV, MP3, FLAC and OGG (via miniaudio).
    /// @param path Path to the audio file.
    /// @return The new asset, or INVALID_SOUND_ASSET on failure.
    virtual SoundAssetID LoadAsset(const char* path) = 0;

    /// Unloads a previously loaded asset.
    ///
    /// Any instances still playing from this asset are stopped first.
    /// @param asset Asset to unload.
    virtual void UnloadAsset(SoundAssetID asset) = 0;

    /// Starts a new playing instance of an asset at a world position.
    ///
    /// The instance is cleaned up automatically when playback finishes
    /// (never, for looping sounds, until StopSound()).
    /// @param asset    Asset to play.
    /// @param position World-space position of the sound.
    /// @param volume   Instance volume in [0, 1].
    /// @param loop     True to repeat until stopped.
    /// @return The new instance, or INVALID_SOUND on failure.
    virtual SoundID PlaySound(SoundAssetID asset, const vec3& position, float volume = 1.0f, bool loop = false) = 0;

    /// Stops a playing sound instance and releases it immediately.
    ///
    /// Safe to call with INVALID_SOUND or an instance that already finished.
    /// @param id Instance to stop.
    virtual void StopSound(SoundID id) = 0;

    /// Moves a playing sound in world space.
    ///
    /// No-op if the sound has already finished.
    /// @param id       Instance to move.
    /// @param position New world-space position.
    virtual void SetSoundPosition(SoundID id, const vec3& position) = 0;

    /// Updates the listener (camera or player) transform used for 3D spatialisation.
    /// @param position World-space listener position.
    /// @param forward  Facing direction; must be a unit vector.
    /// @param up       Up direction; must be a unit vector.
    virtual void SetListenerTransform(const vec3& position, const vec3& forward, const vec3& up) = 0;

    /// Sets the master output volume.
    /// @param volume Volume in [0, 1].
    virtual void SetMasterVolume(float volume) = 0;
};