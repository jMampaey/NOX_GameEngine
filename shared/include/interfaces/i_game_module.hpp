#pragma once

#include "i_module.hpp"
#include <cstdint>

#include "game_context.hpp"

/// @file
/// Interface implemented by game.dll, plus the state blob that survives hot reload.

/// Fixed-size POD blob that carries gameplay state across a hot reload.
///
/// game.dll writes its state into `data[0 .. size-1]` in IGameModule::SaveState,
/// and reads it back in IGameModule::LoadState after the new DLL is loaded.
/// 4 KB is enough for typical gameplay state (player position, health, level
/// index, flags). Increase #MAX_SIZE if the game needs more.
struct StateBlob {
    static constexpr uint32_t MAX_SIZE = 4096; ///< Capacity of #data in bytes.
    uint8_t data[MAX_SIZE] = {};               ///< Serialised state, written by the game.
    uint32_t size = 0;                         ///< Number of bytes of #data in use.
};

/// The game itself, implemented by game.dll.
///
/// The scripting module (IScripting) holds a pointer to this and drives
/// Update() each frame. On hot reload, SaveState() and LoadState() are called
/// around the unload/load cycle to preserve gameplay state.
struct IGameModule : IModule {
    /// Called once after loading.
    ///
    /// The context itself is transient: store any pointers you need for
    /// Update() rather than keeping a reference to @p context.
    /// @param context Access to the engine subsystems.
    /// @return False if the game could not start.
    virtual bool Init(const GameContext& context) = 0;

    /// Called once per frame.
    /// @param deltaTime Frame time in seconds.
    virtual void Update(float deltaTime) = 0;

    /// Called just before the old game.dll is unloaded.
    /// @param[out] blob Write whatever state should survive the reload into it.
    virtual void SaveState(StateBlob& blob) = 0;

    /// Called immediately after the new game.dll is loaded.
    /// @param blob The state that SaveState() wrote.
    virtual void LoadState(const StateBlob& blob) = 0;
};