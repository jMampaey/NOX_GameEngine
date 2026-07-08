#pragma once

#include "i_module.hpp"
#include <cstdint>

#include "game_context.hpp"

// ── State serialization ────────────────────────────────────────────────────
// A fixed-size POD blob passed across the DLL boundary during hot reload.
// game.dll writes its state into data[0..size-1] in SaveState, and reads
// it back in LoadState after the new DLL is loaded.
// 4 KB is enough for typical gameplay state (player position, health,
// level index, flags). Increase k_max_size if your game needs more.
struct StateBlob {
    static constexpr uint32_t MAX_SIZE = 4096;
    uint8_t data[MAX_SIZE] = {};
    uint32_t size = 0;
};

// ── IGameModule ────────────────────────────────────────────────────────────
// Implemented by game.dll. The scripting module holds a pointer to this
// and drives Update each frame. On hot reload, SaveState/LoadState are
// called around the unload/load cycle to preserve gameplay state.
struct IGameModule : IModule {
    // Called once after loading. context provides access to engine subsystems.
    // Store any pointers you need for Update - the context itself is transient.
    virtual bool Init(const GameContext& context) = 0;

    // Called once per frame with the delta time in seconds
    virtual void Update(float deltaTime) = 0;

    // Called just before the old game.dll is unloaded.
    // Write whatever state you want to survive the reload into blob
    virtual void SaveState(StateBlob& blob) = 0;

    // Called immediately after the new game.dll is loaded
    // Read back the state that SaveState wrote
    virtual void LoadState(const StateBlob& blob) = 0;
};
