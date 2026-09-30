#pragma once

#include "i_game_module.hpp"

// Gameplay state that survives a game.dll hot reload (SaveState / LoadState).
// Only real game state lives here. The scene — entities, transforms, meshes,
// materials, rigidbodies — belongs to the editor since Phase 14 and survives a
// hot reload on its own.
struct GameState {
    int score = 0;
    int levelIndex = 0;
};

// ── GameModule ─────────────────────────────────────────────────────────────
// Game behaviour only (Phase 14, Decision 7): it doesn't create, draw or
// simulate the scene. The editor loads the scene from a .noxscene file,
// RenderSystem draws it, and PhysicsSync simulates it in Play mode. Game code
// finds the entities it cares about by name (IScene::FindEntityByName).
class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    GameState   m_state;
    GameContext m_ctx;
};