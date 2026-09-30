#include "game_module.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;
    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // Nothing to tear down: the scene and its assets belong to the editor
    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    (void)deltaTime;
    m_state.score += 1;
    // The debug-draw demo moved to the editor (DebugShowcase, Phase 15)
}

// State

void GameModule::SaveState(StateBlob& blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");
    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);
    printf("Game: SaveState (%u bytes) score=%d\n", blob.size, m_state.score);
}

void GameModule::LoadState(const StateBlob& blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState score=%d\n", m_state.score);
    } else {
        // Expected once after a GameState layout change (e.g. Phase 14 removed
        // the physics fields) — the old blob no longer matches
        printf("Game: LoadState size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// Factory

extern "C" __declspec(dllexport) IGameModule* CreateGame()                         { return new GameModule(); }
extern "C" __declspec(dllexport) void         DestroyGame(const IGameModule* game) { delete game; }