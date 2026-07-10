#include "game_module.hpp"
#include "math.hpp"
#include <cstdio>
#include <cstring>

// ── Cube geometry ──────────────────────────────────────────────────────────
// 24 vertices (4 per face × 6 faces) so each face has its own normal.
// Colors are per-face for easy visual debugging.

static const Vertex kCubeVertices[] = {
    // +Y top (white)
    {{-0.5f, 0.5f, -0.5f}, {0, 1, 0}, 0xFFFFFFFF}, {{0.5f, 0.5f, -0.5f}, {0, 1, 0}, 0xFFFFFFFF},
    {{0.5f, 0.5f, 0.5f}, {0, 1, 0}, 0xFFFFFFFF}, {{-0.5f, 0.5f, 0.5f}, {0, 1, 0}, 0xFFFFFFFF},
    // -Y bottom (gray)
    {{-0.5f, -0.5f, 0.5f}, {0, -1, 0}, 0xFF808080}, {{0.5f, -0.5f, 0.5f}, {0, -1, 0}, 0xFF808080},
    {{0.5f, -0.5f, -0.5f}, {0, -1, 0}, 0xFF808080}, {{-0.5f, -0.5f, -0.5f}, {0, -1, 0}, 0xFF808080},
    // +Z front (red)
    {{-0.5f, -0.5f, 0.5f}, {0, 0, 1}, 0xFF0000FF}, {{0.5f, -0.5f, 0.5f}, {0, 0, 1}, 0xFF0000FF},
    {{0.5f, 0.5f, 0.5f}, {0, 0, 1}, 0xFF0000FF}, {{-0.5f, 0.5f, 0.5f}, {0, 0, 1}, 0xFF0000FF},
    // -Z back (green)
    {{0.5f, -0.5f, -0.5f}, {0, 0, -1}, 0xFF00FF00}, {{-0.5f, -0.5f, -0.5f}, {0, 0, -1}, 0xFF00FF00},
    {{-0.5f, 0.5f, -0.5f}, {0, 0, -1}, 0xFF00FF00}, {{0.5f, 0.5f, -0.5f}, {0, 0, -1}, 0xFF00FF00},
    // +X right (blue)
    {{0.5f, -0.5f, 0.5f}, {1, 0, 0}, 0xFFFF0000}, {{0.5f, -0.5f, -0.5f}, {1, 0, 0}, 0xFFFF0000},
    {{0.5f, 0.5f, -0.5f}, {1, 0, 0}, 0xFFFF0000}, {{0.5f, 0.5f, 0.5f}, {1, 0, 0}, 0xFFFF0000},
    // -X left (yellow)
    {{-0.5f, -0.5f, -0.5f}, {-1, 0, 0}, 0xFF00FFFF}, {{-0.5f, -0.5f, 0.5f}, {-1, 0, 0}, 0xFF00FFFF},
    {{-0.5f, 0.5f, 0.5f}, {-1, 0, 0}, 0xFF00FFFF}, {{-0.5f, 0.5f, -0.5f}, {-1, 0, 0}, 0xFF00FFFF},
};

static const uint32_t kCubeIndices[] = {
    0, 1, 2, 0, 2, 3, // top
    4, 5, 6, 4, 6, 7, // bottom
    8, 9, 10, 8, 10, 11, // front
    12, 13, 14, 12, 14, 15, // back
    16, 17, 18, 16, 18, 19, // right
    20, 21, 22, 20, 22, 23, // left
};

static constexpr uint32_t kCubeVertexCount = sizeof(kCubeVertices) / sizeof(kCubeVertices[0]);
static constexpr uint32_t kCubeIndexCount = sizeof(kCubeIndices) / sizeof(kCubeIndices[0]);

// ── GameModule ─────────────────────────────────────────────────────────────

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;

    // ── Create scene entities ──────────────────────────────────────────────
    if (m_ctx.scene) {
        m_floorEntity = m_ctx.scene->CreateEntity("Floor");
        m_boxEntity = m_ctx.scene->CreateEntity("Box");
        m_ctx.scene->SetLocalPosition(m_floorEntity, {0.f, -1.f, 0.f});
        m_ctx.scene->SetLocalPosition(m_boxEntity, {m_state.playerX, m_state.playerY, m_state.playerZ});
    }

    // ── Create physics bodies ──────────────────────────────────────────────
    if (m_ctx.physics) {
        m_floorBody = m_ctx.physics->CreateBody({
            .shape = ShapeType::Box, .position = {0.f, -1.f, 0.f}, .half_extents = {10.f, 0.5f, 10.f}, .is_static = true
        });
        m_boxBody = m_ctx.physics->CreateBody({
            .shape = ShapeType::Box, .position = {m_state.playerX, m_state.playerY, m_state.playerZ},
            .half_extents = {0.5f, 0.5f, 0.5f}, .mass = 1.f, .is_static = false
        });
    }

    // ── Upload cube mesh ───────────────────────────────────────────────────
    if (m_ctx.renderer) {
        m_cubeMesh = m_ctx.renderer->UploadMesh(kCubeVertices, kCubeVertexCount, kCubeIndices, kCubeIndexCount);

        if (m_cubeMesh == INVALID_MESH) printf("Game: cube mesh upload failed\n");
        else printf("Game: cube mesh uploaded (handle=%u)\n", m_cubeMesh);
    }

    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // Destroy mesh before physics/scene teardown
    if (m_ctx.renderer && m_cubeMesh != INVALID_MESH) {
        m_ctx.renderer->DestroyMesh(m_cubeMesh);
        m_cubeMesh = INVALID_MESH;
    }

    if (m_ctx.physics) {
        if (m_boxBody != INVALID_BODY) m_ctx.physics->DestroyBody(m_boxBody);
        if (m_floorBody != INVALID_BODY) m_ctx.physics->DestroyBody(m_floorBody);
    }

    if (m_ctx.scene) {
        if (m_boxEntity != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_boxEntity);
        if (m_floorEntity != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_floorEntity);
    }

    m_floorBody = INVALID_BODY;
    m_boxBody = INVALID_BODY;
    m_floorEntity = INVALID_ENTITY;
    m_boxEntity = INVALID_ENTITY;

    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    m_state.score += 1;

    // Step physics
    if (m_ctx.physics) m_ctx.physics->Step(deltaTime);

    // Sync physics transform into scene
    if (m_ctx.physics && m_ctx.scene && m_boxBody != INVALID_BODY && m_boxEntity != INVALID_ENTITY) {
        vec3 pos = {}, rot = {};
        m_ctx.physics->GetTransform(m_boxBody, &pos, &rot);
        m_ctx.scene->SetLocalPosition(m_boxEntity, pos);
        m_ctx.scene->SetLocalRotation(m_boxEntity, rot);

        m_state.playerX = pos.x;
        m_state.playerY = pos.y;
        m_state.playerZ = pos.z;
    }

    // ── Draw meshes ────────────────────────────────────────────────────────
    // DrawMesh must be called between BeginOffscreen and EndOffscreen.
    // The renderer's offscreen list is open during game Update — this is
    // the correct time to submit draw calls.
    if (m_ctx.renderer && m_cubeMesh != INVALID_MESH) {
        // Draw the falling box at its current physics position
        mat4 world = Math::TRS({m_state.playerX, m_state.playerY, m_state.playerZ}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
        m_ctx.renderer->DrawMesh(m_cubeMesh, world);

        // Draw the floor as a flat scaled cube
        mat4 floor_world = Math::TRS({0.f, -1.f, 0.f}, {0.f, 0.f, 0.f}, {20.f, 0.5f, 20.f});
        m_ctx.renderer->DrawMesh(m_cubeMesh, floor_world);
    }
}

void GameModule::SaveState(StateBlob& blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");
    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);
    printf("Game: SaveState (%u bytes) — score=%d pos=(%.2f, %.2f, %.2f)\n", blob.size, m_state.score, m_state.playerX,
           m_state.playerY, m_state.playerZ);
}

void GameModule::LoadState(const StateBlob& blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState — score=%d pos=(%.2f, %.2f, %.2f)\n", m_state.score, m_state.playerX, m_state.playerY,
               m_state.playerZ);
    }
    else { printf("Game: LoadState — size mismatch (%u vs %zu), starting fresh\n", blob.size, sizeof(GameState)); }
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IGameModule* CreateGame() { return new GameModule(); }
extern "C" __declspec(dllexport) void DestroyGame(const IGameModule* game) { delete game; }
