#include "game_module.hpp"

bool GameModule::Init() {
    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() { printf("Game: Shutdown\n"); }

void GameModule::Update(float deltaTime) {
    // Stub — replace with real gameplay logic
    m_state.score -= 1;
    (void) deltaTime;
}

void GameModule::SaveState(StateBlob& blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");

    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);

    printf("Game: SaveState (%u bytes) — score=%d level=%d\n", blob.size, m_state.score, m_state.levelIndex);
}

void GameModule::LoadState(const StateBlob& blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState — score=%d level=%d\n", m_state.score, m_state.levelIndex);
    }
    else {
        printf("Game: LoadState — blob size mismatch (%u vs %zu), " "starting fresh\n", blob.size, sizeof(GameState));
    }
}


// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IGameModule* CreateGame() { return new GameModule(); }

extern "C" __declspec(dllexport) void DestroyGame(IGameModule* game) { delete game; }
