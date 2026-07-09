#pragma once

#include "i_game_module.hpp"
#include <cstdio>
#include <cstring>

struct GameState {
    float playerX = 0.0f;
    float playerY = 5.0f;
    float playerZ = 0.0f;
    int score = 0;
    int levelIndex = 0;
};

class GameModule : public IGameModule {
public:
    bool Init(const GameContext& ctx) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    GameState m_state;
    GameContext m_ctx;

    BodyID m_floorBody = INVALID_BODY;
    BodyID m_boxBody = INVALID_BODY;
    EntityID m_floorEntity = INVALID_ENTITY;
    EntityID m_boxEntity = INVALID_ENTITY;
    MeshHandle m_cubeMesh = INVALID_MESH;
};
