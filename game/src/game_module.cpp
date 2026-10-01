#include "game_module.hpp"
#include "math.hpp"
#include "log.hpp"
#include "component_registry.hpp"

// Every component header, so each one lands in game.dll's component list
#include "components/health.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;

    // Register this DLL's components. The engine unregisters them when it
    // unloads game.dll (see game_context.hpp), so Shutdown doesn't.
    if (m_ctx.components) {
        const RegisterAllResult result = RegisterAllComponents(*m_ctx.components, ComponentOwner::Game);
        Log::Info("Game: registered {} component(s){}", result.registered,
                  result.failed > 0 ? " - some failed, see errors above" : "");
    }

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

    if (m_ctx.scene) {
        const EntityID player = m_ctx.scene->FindEntityByName("Player");
        if (Health* hp = m_ctx.scene->Get<Health>(player)) {
            hp->current -= 0.1f;
            Log::Info("Health: {:.1f}", hp->current);
        }
    }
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