#pragma once

#include "i_game_module.hpp"

// Gameplay state that survives a game.dll hot reload (SaveState / LoadState).
// Only real game state lives here. The scene — entities, transforms, meshes,
// materials, rigidbodies — belongs to the editor since Phase 14 and survives a
// hot reload on its own.
// score stays the first field: the scripting tests read it through SaveState.
struct GameState {
    int score = 0;
    int levelIndex = 0;

    // Phase 28 input test: the "Player" entity's jump, so a hot reload in
    // mid-air carries on
    float velocityY = 0.f;
    float groundY   = 0.f;
    bool  airborne  = false;
};

// ── GameModule ─────────────────────────────────────────────────────────────
// Game behaviour only (Phase 14, Decision 7): it doesn't create, draw or
// simulate the scene. The editor loads the scene from a .noxscene file,
// RenderSystem draws it, and PhysicsSync simulates it in Play mode. Game code
// finds the entities it cares about by name (IScene::FindEntityByName).
//
// Phase 28 input test: an entity named "Player" (no RigidBody — physics would
// move it instead) walks with the Move action and jumps with Jump. A
// stand-in until the character controller (Phase 29).
class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    void UpdatePlayer(float deltaTime);

    GameState   m_state;
    GameContext m_ctx;
    bool        m_warnedNoPlayer = false;
};