#pragma once

#include "i_game_module.hpp"
#include "movement_lab.hpp"

// Gameplay state that survives a game.dll hot reload (SaveState / LoadState).
// Only real game state lives here. The scene — entities, transforms, meshes,
// materials, rigidbodies, character controllers — belongs to the editor since
// Phase 14 and survives a hot reload on its own (the character's runtime
// fields are kept by the component snapshot, Phase 29).
// score stays the first field: the scripting tests read it through SaveState.
struct GameState {
    int score = 0;
    int levelIndex = 0;
};

// ── GameModule ─────────────────────────────────────────────────────────────
// Game behaviour only (Phase 14, Decision 7): it doesn't create, draw or
// simulate the scene. The editor loads the scene from a .noxscene file,
// RenderSystem draws it, and PhysicsSync simulates it in Play mode. Game code
// finds the entities it cares about by name (IScene::FindEntityByName).
//
// Phase 29, Step 4: the entity named "Player" has a nox.CharacterController.
// GameModule only says what the player wants — moveVelocity from Move (walk,
// or run while Run is held) and jumpSpeed from Jump; the engine moves the
// capsule in the fixed step, with gravity, collisions, steps and slopes.
// Movement is along the world axes until the follow camera (Step 5).
class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    void UpdatePlayer();
    [[nodiscard]] float CameraYaw() const; // first nox.ThirdPersonCamera (Phase 29, Step 5)

    GameState   m_state;
    GameContext m_ctx;
    bool        m_warnedNoPlayer     = false;
    bool        m_warnedNoController = false;

    // Live movement measurements drawn with debug draw (character test level).
    // Not part of GameState: a hot reload simply starts measuring again.
    MovementLab m_lab;
};