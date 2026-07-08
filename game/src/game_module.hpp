#include "i_game_module.hpp"
#include <cstdio>
#include <cstring>

// ── GameState ──────────────────────────────────────────────────────────────
// Everything you want to survive a hot reload goes here.
// Keep it POD so it's safe to memcpy into a StateBlob.
struct GameState {
    float playerX = 0.0f;
    float playerY = 0.0f;
    float playerZ = 0.0f;
    int score = 0;
    int levelIndex = 0;
};

// ── GameModule ─────────────────────────────────────────────────────────────

class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    GameState m_state;
    GameContext m_context;

    // Physics bodies owned by game code
    BodyID m_floorBody = INVALID_BODY;
    BodyID m_boxBody = INVALID_BODY;

    // Scene entities owned by game code
    EntityID m_floorEntity = INVALID_ENTITY;
    EntityID m_boxEntity = INVALID_ENTITY;
};
