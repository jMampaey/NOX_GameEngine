#pragma once

#include "i_game_module.hpp"
#include "asset_events.hpp"

struct GameState {
    float playerX = 0.0f;
    float playerY = 5.0f;
    float playerZ = 0.0f;
    int score = 0;
    int levelIndex = 0;

    // Last position reported by physics — used to detect inspector-driven
    // transform edits that need to be pushed back to the physics body.
    float lastPhysX = 0.f;
    float lastPhysY = 5.f;
    float lastPhysZ = 0.f;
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
    MaterialHandle m_boxMaterial   = INVALID_MATERIAL;
    MaterialHandle m_floorMaterial = INVALID_MATERIAL;

    // Asset paths — registry owns the handles
    static constexpr const char* CUBE_MESH_PATH = "assets/cube.noxmesh";
    static constexpr const char* FLOOR_MESH_PATH = "assets/floor.noxmesh";
    static constexpr const char* CHECKER_TEXTURE_PATH = "assets/checkerboard.noxtex";
    static constexpr const char* GRID_TEXTURE_PATH = "assets/grid.noxtex";
};