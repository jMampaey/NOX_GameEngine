#include "game_module.hpp"
#include "math.hpp"
#include "log.hpp"
#include "component_registry.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

namespace {

// Phase 28 input test tuning
constexpr float kMoveSpeed = 5.f;   // m/s at full stick / key
constexpr float kJumpSpeed = 7.f;   // m/s upwards at take-off
constexpr float kGravity   = -20.f; // m/s², snappier than real gravity

// Hashes: computed at compile time, valid across hot reloads
constexpr ActionId kMove   = InputAction("Move");
constexpr ActionId kJump   = InputAction("Jump");
constexpr ActionId kAttack = InputAction("Attack");

} // namespace

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;

    // Register this DLL's components. The engine unregisters them when it
    // unloads game.dll (see game_context.hpp), so Shutdown doesn't.
    if (m_ctx.components) {
        const RegisterAllResult result = RegisterAllComponents(*m_ctx.components, ComponentOwner::Game);
        Log::Info("Game: registered {} component(s){}", result.registered,
                  result.failed > 0 ? " - some failed, see errors above" : "");
    }

    m_warnedNoPlayer = false;
    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // Nothing to tear down: the scene and its assets belong to the editor
    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    m_state.score += 1;
    // The debug-draw demo moved to the editor (DebugShowcase, Phase 15)
    UpdatePlayer(deltaTime);
}

// ── Phase 28 input test ────────────────────────────────────────────────────
// Input is read here, in Update (once per frame) — never in a physics step.

void GameModule::UpdatePlayer(const float deltaTime) {
    if (!m_ctx.input || !m_ctx.scene) return; // tests pass GameContext{}

    // Looked up every frame: Stop restores the scene, so ids can change
    const EntityID player = m_ctx.scene->FindEntityByName("Player");
    if (player == INVALID_ENTITY) {
        if (!m_warnedNoPlayer) Log::Info("Game: no entity named 'Player' - the input test does nothing");
        m_warnedNoPlayer = true;
        return;
    }
    m_warnedNoPlayer = false;

    vec3 position, rotation, scale;
    m_ctx.scene->GetLocalTransform(player, &position, &rotation, &scale);

    // Move: +x right, +y forward (away from a camera looking down -Z)
    const vec2 move = m_ctx.input->Axis2D(kMove);
    position.x += move.x * kMoveSpeed * deltaTime;
    position.z -= move.y * kMoveSpeed * deltaTime;

    // Jump: only from the ground
    if (m_ctx.input->Pressed(kJump) && !m_state.airborne) {
        m_state.airborne  = true;
        m_state.groundY   = position.y;
        m_state.velocityY = kJumpSpeed;
    }
    if (m_state.airborne) {
        m_state.velocityY += kGravity * deltaTime;
        position.y += m_state.velocityY * deltaTime;
        if (position.y <= m_state.groundY) {
            position.y        = m_state.groundY;
            m_state.velocityY = 0.f;
            m_state.airborne  = false;
        }
    }

    if (m_ctx.input->Pressed(kAttack)) Log::Info("Game: Attack");

    m_ctx.scene->SetLocalPosition(player, position);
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
        // Expected once after a GameState layout change (e.g. Phase 28 added
        // the jump fields) — the old blob no longer matches
        printf("Game: LoadState size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// Factory

extern "C" __declspec(dllexport) IGameModule* CreateGame()                         { return new GameModule(); }
extern "C" __declspec(dllexport) void         DestroyGame(const IGameModule* game) { delete game; }