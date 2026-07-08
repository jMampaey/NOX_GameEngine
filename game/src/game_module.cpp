#include "game_module.hpp"

bool GameModule::Init(const GameContext& ctx) {
    m_context = ctx;

    // ── Create scene entities ──────────────────────────────────────────────
    if (m_context.scene) {
        m_floorEntity = m_context.scene->CreateEntity("Floor");
        m_boxEntity   = m_context.scene->CreateEntity("Box");
        m_context.scene->SetLocalPosition(m_floorEntity, {0.f, -1.f, 0.f});
        m_context.scene->SetLocalPosition(m_boxEntity,   {m_state.playerX, m_state.playerY, m_state.playerZ});
    }

    // ── Create physics bodies ──────────────────────────────────────────────
    if (m_context.physics) {
        m_floorBody = m_context.physics->CreateBody({
            .shape        = ShapeType::Box,
            .position     = {0.f, -1.f, 0.f},
            .half_extents = {10.f, 0.5f, 10.f},
            .is_static    = true
        });
        m_boxBody = m_context.physics->CreateBody({
            .shape        = ShapeType::Box,
            .position     = {m_state.playerX, m_state.playerY, m_state.playerZ},
            .half_extents = {0.5f, 0.5f, 0.5f},
            .mass         = 1.f,
            .is_static    = false
        });
    }

    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // Destroy physics bodies before the module is unloaded
    if (m_context.physics) {
        if (m_boxBody   != INVALID_BODY) m_context.physics->DestroyBody(m_boxBody);
        if (m_floorBody != INVALID_BODY) m_context.physics->DestroyBody(m_floorBody);
    }

    // Destroy scene entities
    if (m_context.scene) {
        if (m_boxEntity   != INVALID_ENTITY) m_context.scene->DestroyEntity(m_boxEntity);
        if (m_floorEntity != INVALID_ENTITY) m_context.scene->DestroyEntity(m_floorEntity);
    }

    m_floorBody   = INVALID_BODY;
    m_boxBody     = INVALID_BODY;
    m_floorEntity = INVALID_ENTITY;
    m_boxEntity   = INVALID_ENTITY;

    printf("Game: Shutdown\n");
}

void GameModule::Update(float deltaTime) {
    m_state.score += 1;

    // Push the box to the left
    if (m_context.physics && m_boxBody != INVALID_BODY)
        m_context.physics->SetVelocity(m_boxBody, {2.f, 0.f, 0.f});

    // Step physics
    if (m_context.physics)
        m_context.physics->Step(deltaTime);

    // Sync the box physics transform into the scene so the inspector shows it
    if (m_context.physics && m_context.scene && m_boxBody != INVALID_BODY && m_boxEntity != INVALID_ENTITY) {
        vec3 pos = {}, rot = {};
        m_context.physics->GetTransform(m_boxBody, &pos, &rot);
        m_context.scene->SetLocalPosition(m_boxEntity, pos);
        m_context.scene->SetLocalRotation(m_boxEntity, rot);

        // Keep game state in sync so SaveState captures the last known position
        m_state.playerX = pos.x;
        m_state.playerY = pos.y;
        m_state.playerZ = pos.z;
    }
}

void GameModule::SaveState(StateBlob& blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");

    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);

    printf("Game: SaveState (%u bytes) — score=%d level=%d pos=(%.2f, %.2f, %.2f)\n",
           blob.size, m_state.score, m_state.levelIndex,
           m_state.playerX, m_state.playerY, m_state.playerZ);
}

void GameModule::LoadState(const StateBlob& blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState — score=%d level=%d pos=(%.2f, %.2f, %.2f)\n",
               m_state.score, m_state.levelIndex,
               m_state.playerX, m_state.playerY, m_state.playerZ);
    } else {
        printf("Game: LoadState — blob size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IGameModule* CreateGame()                   { return new GameModule(); }
extern "C" __declspec(dllexport) void         DestroyGame(IGameModule* game) { delete game; }