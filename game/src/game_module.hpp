#pragma once

#include "i_game_module.hpp"
#include "asset_events.hpp"

struct GameState {
    // Current position — written by physics each frame and used to detect
    // inspector position edits (scene pos ≠ lastPhys* → user edited it).
    float playerX = 0.0f;
    float playerY = 5.0f;
    float playerZ = 0.0f;

    // Last rotation returned by physics — compared against the scene entity's
    // rotation each frame to detect inspector edits (same pattern as position).
    float lastPhysRX = 0.0f;
    float lastPhysRY = 0.0f;
    float lastPhysRZ = 0.0f;

    int score = 0;
    int levelIndex = 0;
};

class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    static void AssetUpdatedCallback(const void* data, void* userPtr);
    void OnAssetUpdated(const void* eventData);

    GameState m_state;
    GameContext m_ctx;

    BodyID m_floorBody = INVALID_BODY;
    BodyID m_boxBody = INVALID_BODY;
    EntityID m_floorEntity = INVALID_ENTITY;
    EntityID m_boxEntity = INVALID_ENTITY;

    // Drives the free-standing debug shape demo in Update (not saved across
    // hot reloads — restarting the animation is harmless)
    float m_debugTime       = 0.f;
    float m_debugSpawnTimer = 0.f; // spawns the timed-shape demo once per second
    float m_debugTrailTimer = 0.f; // drops a trail marker every 0.05 s

    // Asset paths — registry owns the handles
    static constexpr const char* CUBE_MESH_PATH = "assets/cube.noxmesh";
    static constexpr const char* FLOOR_MESH_PATH = "assets/floor.noxmesh";
    static constexpr const char* CHECKER_TEXTURE_PATH = "assets/checkerboard.noxtex";
    static constexpr const char* GRID_TEXTURE_PATH = "assets/grid.noxtex";
};