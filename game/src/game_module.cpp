#include "game_module.hpp"
#include "animation_events.hpp"
#include "attack_logic.hpp"
#include "health.hpp"
#include "math.hpp"
#include "log.hpp"
#include "component_registry.hpp"
#include "nox_anim.hpp" // NoxNotifyHash
#include "player_animator.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

namespace {
    // Player tuning (Phase 29, Step 4)
    constexpr float kWalkSpeed = 4.f; // m/s at full stick / key
    constexpr float kRunSpeed = 7.f; // m/s while Run is held
    constexpr float kJumpSpeed = 6.f; // m/s upwards at take-off: ~1.8 m with 9.81 gravity

    // Hashes: computed at compile time, valid across hot reloads
    constexpr ActionId kMove = InputAction("Move");
    constexpr ActionId kRun = InputAction("Run");
    constexpr ActionId kJump = InputAction("Jump");
    constexpr ActionId kAttack = InputAction("Attack");

    // Animation notifies (Skeletal animation, step 6)
    constexpr uint32_t kHit = NoxNotifyHash("Hit");
    constexpr uint32_t kFootstep = NoxNotifyHash("Footstep");
} // namespace

bool GameModule::Init(const GameContext &context) {
    m_ctx = context;

    // Register this DLL's components. The engine unregisters them when it
    // unloads game.dll (see game_context.hpp), so Shutdown doesn't.
    if (m_ctx.components) {
        const RegisterAllResult result = RegisterAllComponents(*m_ctx.components, ComponentOwner::Game);
        Log::Info("Game: registered {} component(s){}", result.registered,
                  result.failed > 0 ? " - some failed, see errors above" : "");
    }
    if (m_ctx.eventBus) m_ctx.eventBus->Subscribe(EVENT_ANIMATION_NOTIFY, &GameModule::OnNotify, this);

    m_warnedNoPlayer = false;
    m_warnedNoController = false;
    m_warnedNoAnimator = false;
    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // The scene and its assets belong to the editor; only the event callback
    // points into this DLL, so it must go before the DLL is unloaded
    if (m_ctx.eventBus) m_ctx.eventBus->Unsubscribe(EVENT_ANIMATION_NOTIFY, &GameModule::OnNotify);
    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    m_state.score += 1;
    // The debug-draw demo moved to the editor (DebugShowcase, Phase 15)
    UpdatePlayer();
    UpdateAttacks(deltaTime);
    m_lab.Update(m_ctx, deltaTime); // after the player: shows what was just requested
}

// ── Player (Phase 29, Step 4) ──────────────────────────────────────────────
// Input is read here, in Update (once per frame) — never in a physics step.
// The controller's fields are a request: the next fixed step uses them.

void GameModule::UpdatePlayer() {
    if (!m_ctx.input || !m_ctx.scene) return; // tests pass GameContext{}

    // Looked up every frame: Stop restores the scene, so ids can change
    const EntityID player = m_ctx.scene->FindEntityByName("Player");
    if (player == INVALID_ENTITY) {
        if (!m_warnedNoPlayer) Log::Info("Game: no entity named 'Player' - nothing to control");
        m_warnedNoPlayer = true;
        return;
    }
    m_warnedNoPlayer = false;

    CharacterControllerComponent *controller = m_ctx.scene->Get<CharacterControllerComponent>(player);
    if (!controller) {
        if (!m_warnedNoController)
            Log::Warning("Game: 'Player' has no nox.CharacterController - add one in the Inspector to move it");
        m_warnedNoController = true;
        return;
    }
    m_warnedNoController = false;

    // Animation first: an attack slows the movement requested below
    const float horizontal =
            sqrtf(controller->velocity.x * controller->velocity.x + controller->velocity.z * controller->velocity.z);
    const float moveScale = AnimatePlayer(horizontal, m_ctx.input->Pressed(kAttack));

    // Move: +x right, +y forward — relative to the follow camera (Step 5), so
    // "forward" is always into the screen. Without one: world -Z, like Step 4.
    const vec2 move = m_ctx.input->Axis2D(kMove);
    const float speed = (m_ctx.input->Held(kRun) ? kRunSpeed : kWalkSpeed) * moveScale;

    const float yaw = CameraYaw() * Math::TO_RAD;
    const vec3 forward = {-sinf(yaw), 0.f, -cosf(yaw)}; // flat: pitch doesn't slow you down
    const vec3 right = {cosf(yaw), 0.f, -sinf(yaw)};
    const vec3 dir = right * move.x + forward * move.y;
    controller->moveVelocity = dir * speed;

    // Face where we walk (the mesh child turns with it). Only while moving,
    // so letting go of the stick keeps the last heading.
    if (dir.x * dir.x + dir.z * dir.z > 0.01f) {
        vec3 p, r, s;
        m_ctx.scene->GetLocalTransform(player, &p, &r, &s);
        r.y = atan2f(-dir.x, -dir.z) * Math::TO_DEG; // yaw that turns -Z onto dir
        m_ctx.scene->SetLocalRotation(player, r);
    }

    // Jump: the engine only takes off if the character is on the ground
    if (m_ctx.input->Pressed(kJump)) controller->jumpSpeed = kJumpSpeed;
}

// ── Player animation (Skeletal animation, step 6) ──────────────────────────
// The body is the first entity with a game.PlayerAnimation; it needs a
// nox.Animator too. Without one the player still moves, unanimated.

float GameModule::AnimatePlayer(const float horizontalSpeed, const bool attackPressed) {
    EntityID body = INVALID_ENTITY;
    if (m_ctx.scene->GetEntitiesWith(ComponentID<PlayerAnimation>(), &body, 1) == 0) {
        if (attackPressed) Log::Info("Game: Attack (no game.PlayerAnimation in the scene to play it)");
        return 1.f;
    }
    PlayerAnimation *anim = m_ctx.scene->Get<PlayerAnimation>(body);
    AnimatorComponent *animator = m_ctx.scene->Get<AnimatorComponent>(body);
    if (!anim || !animator) {
        if (!m_warnedNoAnimator)
            Log::Warning("Game: the entity with game.PlayerAnimation has no nox.Animator - add one to animate it");
        m_warnedNoAnimator = true;
        return 1.f;
    }
    m_warnedNoAnimator = false;

    PlayerAnimationInput input;
    input.horizontalSpeed = horizontalSpeed;
    input.attackPressed = attackPressed;
    return UpdatePlayerAnimation(*anim, *animator, input);
}

void GameModule::OnNotify(const void *data, void *user) {
    const auto &event = *static_cast<const AnimationNotifyEvent *>(data);
    auto &game = *static_cast<GameModule *>(user);
    if (event.nameHash == kHit) {
        ++game.m_hits;
        Log::Info("Game: Hit #{} ({:.2f} s into the attack)", game.m_hits, event.time);
    }
    // HitStart / HitEnd open and close the window of the attack on that animator's entity
    if (game.m_ctx.scene)
        if (Attack *attack = game.m_ctx.scene->Get<Attack>(event.entity))
            AttackLogic::OnNotify(*attack, event.nameHash);

    // A footstep (until audio components exist): logged, and a short marker at the feet
    if (event.nameHash == kFootstep) {
        ++game.m_footsteps;
        Log::Debug("Game: Footstep #{} ({:.2f} s into the clip)", game.m_footsteps, event.time);
        if (game.m_ctx.debugDraw && game.m_ctx.scene) {
            mat4 world;
            game.m_ctx.scene->GetWorldTransform(event.entity, &world);
            const vec3 feet = {world.m[3][0], world.m[3][1], world.m[3][2]};
            DebugDrawOptions options;
            options.duration = 0.25f; // visible for a quarter second, then gone
            game.m_ctx.debugDraw->DrawPoint(feet, 0.15f, {0.3f, 0.8f, 1.f}, options);
        }
    }
}

// ── Attacks (Physics triggers and a first attack, step 5) ──────────────────
// Once per frame, after the player: the poses are last frame's animation, so
// sweeping from last frame's pose to this one covers the whole swing.

void GameModule::UpdateAttacks(const float deltaTime) {
    if (!m_ctx.scene || !m_ctx.physics) return; // tests pass GameContext{}

    EntityID attackers[16];
    const uint32_t count = m_ctx.scene->GetEntitiesWith(ComponentID<Attack>(), attackers, 16);
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        const EntityID attacker = attackers[i];
        Attack *attack = m_ctx.scene->Get<Attack>(attacker);
        if (!attack || !attack->active) continue;

        // The hitbox: the blade entity, or the attacker itself without one
        EntityID blade = m_ctx.scene->FindEntityByUUID(attack->hitbox);
        if (blade == INVALID_ENTITY) blade = attacker;
        mat4 world;
        m_ctx.scene->GetWorldTransform(blade, &world);
        vec3 position, rotation;
        Math::DecomposeTRS(world, &position, &rotation, nullptr);

        // Room for a whole swing's worth of hits: a smaller buffer would make Sweep
        // stop early, and the targets it didn't get to would be skipped, not deferred
        AttackLogic::Hit hits[Attack::kMaxHits];
        const uint32_t hitCount = AttackLogic::Sweep(*attack, *m_ctx.physics, *m_ctx.scene, attacker, position,
                                                     rotation, deltaTime, hits, Attack::kMaxHits);

        mat4 attackerWorld;
        m_ctx.scene->GetWorldTransform(attacker, &attackerWorld);
        const vec3 from = {attackerWorld.m[3][0], attackerWorld.m[3][1], attackerWorld.m[3][2]};
        for (uint32_t h = 0; h < hitCount; ++h) {
            AttackLogic::Apply(*m_ctx.scene, *m_ctx.physics, *attack, from, hits[h]);
            char name[64];
            m_ctx.scene->GetEntityName(hits[h].entity, name, sizeof(name));
            const Health *health = m_ctx.scene->Get<Health>(hits[h].entity);
            if (health) Log::Info("Game: hit '{}' - health {:.0f} / {:.0f}", name, health->current, health->max);
            else Log::Info("Game: hit '{}'", name);
        }

        // The hit window, by eye (D7): the hitbox in red while it is open
        if (m_ctx.debugDraw)
            m_ctx.debugDraw->DrawBox(Math::TRS(position, rotation, attack->hitboxHalfExtents), {1.f, 0.15f, 0.15f});
    }
}

// Yaw of the first follow camera in the scene, in degrees; 0 (looking down
// -Z) without one. Read every frame: it is a runtime field of the component.
float GameModule::CameraYaw() const {
    EntityID camera = INVALID_ENTITY;
    if (m_ctx.scene->GetEntitiesWith(ComponentID<ThirdPersonCameraComponent>(), &camera, 1) == 0) return 0.f;
    const ThirdPersonCameraComponent *rig = m_ctx.scene->Get<ThirdPersonCameraComponent>(camera);
    return rig ? rig->yaw : 0.f;
}

// State

void GameModule::SaveState(StateBlob &blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");
    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);
    printf("Game: SaveState (%u bytes) score=%d\n", blob.size, m_state.score);
}

void GameModule::LoadState(const StateBlob &blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState score=%d\n", m_state.score);
    } else {
        // Expected once after a GameState layout change (e.g. Phase 29 removed
        // the hand-written jump fields) — the old blob no longer matches
        printf("Game: LoadState size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// Factory

extern "C" __declspec(dllexport) IGameModule *CreateGame() { return new GameModule(); }
extern "C" __declspec(dllexport) void DestroyGame(const IGameModule *game) { delete game; }
