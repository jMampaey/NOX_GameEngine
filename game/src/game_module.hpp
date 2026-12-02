#pragma once

#include "i_game_module.hpp"
#include "movement_lab.hpp"

#include <cstdint>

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
//
// Skeletal animation, step 6: the first entity with a game.PlayerAnimation
// (and a nox.Animator) is the player's body. It plays idle / run from the
// controller's speed and the attack clip on Attack (player_animation.hpp).
// The attack's "Hit" notify arrives as EVENT_ANIMATION_NOTIFY (OnNotify).
//
// Physics triggers and a first attack, step 5: the attack clip's "HitStart"
// and "HitEnd" notifies open and close the hit window of the game.Attack on
// the same entity; UpdateAttacks sweeps its hitbox every frame in between
// (AttackLogic), damages game.Health and knocks props away.
class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    void UpdatePlayer();
    void UpdateAttacks(float deltaTime); // every game.Attack with an open hit window (attack.hpp)
    [[nodiscard]] float CameraYaw() const; // first nox.ThirdPersonCamera (Phase 29, Step 5)

    // The player's animation for this frame; returns the movement scale
    float AnimatePlayer(float horizontalSpeed, bool attackPressed);

    // EVENT_ANIMATION_NOTIFY. Subscribed in Init, unsubscribed in Shutdown:
    // the callback lives in game.dll, which a hot reload unloads.
    static void OnNotify(const void* data, void* user);

    GameState   m_state;
    GameContext m_ctx;
    bool        m_warnedNoPlayer     = false;
    bool        m_warnedNoController = false;
    bool        m_warnedNoAnimator   = false;
    uint32_t    m_hits               = 0; // "Hit" notifies this session (log only)
    uint32_t m_footsteps = 0; // footstep notifies seen (debug)

    // Live movement measurements drawn with debug draw (character test level).
    // Not part of GameState: a hot reload simply starts measuring again.
    MovementLab m_lab;
};