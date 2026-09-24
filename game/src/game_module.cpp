#include "game_module.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;

    // Create scene entities
    if (m_ctx.scene) {
        m_floorEntity = m_ctx.scene->CreateEntity("Floor");
        m_boxEntity   = m_ctx.scene->CreateEntity("Box");
        m_ctx.scene->SetLocalPosition(m_floorEntity, {0.f, -1.f, 0.f});
        m_ctx.scene->SetLocalPosition(m_boxEntity,   {m_state.playerX, m_state.playerY, m_state.playerZ});
    }

    // Create physics bodies
    if (m_ctx.physics) {
        m_floorBody = m_ctx.physics->CreateBody({
            .shape        = ShapeType::Box,
            .position     = {0.f, -1.f, 0.f},
            .half_extents = {10.f, 0.5f, 10.f},
            .is_static    = true
        });
        m_boxBody = m_ctx.physics->CreateBody({
            .shape        = ShapeType::Box,
            .position     = {m_state.playerX, m_state.playerY, m_state.playerZ},
            .half_extents = {0.5f, 0.5f, 0.5f},
            .mass         = 1.f,
            .is_static    = false
        });
    }

    // Load meshes and textures via registries
    if (m_ctx.meshRegistry && m_ctx.renderer) {
        m_ctx.meshRegistry->Load(CUBE_MESH_PATH,  m_ctx.renderer);
        m_ctx.meshRegistry->Load(FLOOR_MESH_PATH, m_ctx.renderer);
    }
    if (m_ctx.textureRegistry && m_ctx.renderer)
        m_ctx.textureRegistry->Load(CHECKER_TEXTURE_PATH, m_ctx.renderer);
    if (m_ctx.textureRegistry && m_ctx.renderer)
        m_ctx.textureRegistry->Load(GRID_TEXTURE_PATH, m_ctx.renderer);

    // Subscribe to asset hot-reload events
    if (m_ctx.eventBus)
        m_ctx.eventBus->Subscribe(EVENT_ASSET_UPDATED, AssetUpdatedCallback, this);

    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    if (m_ctx.eventBus)
        m_ctx.eventBus->Unsubscribe(EVENT_ASSET_UPDATED, AssetUpdatedCallback);

    // Unload only the assets this module loaded — the registries are owned by
    // the editor and must not be fully shut down here. Calling Shutdown() on a
    // registry from game.dll would destroy assets the editor loaded independently
    // and is not this module's responsibility.
    if (m_ctx.meshRegistry && m_ctx.renderer) {
        m_ctx.meshRegistry->Unload(CUBE_MESH_PATH,  m_ctx.renderer);
        m_ctx.meshRegistry->Unload(FLOOR_MESH_PATH, m_ctx.renderer);
    }
    if (m_ctx.textureRegistry && m_ctx.renderer) {
        m_ctx.textureRegistry->Unload(CHECKER_TEXTURE_PATH, m_ctx.renderer);
        m_ctx.textureRegistry->Unload(GRID_TEXTURE_PATH,    m_ctx.renderer);
    }

    if (m_ctx.physics) {
        if (m_boxBody   != INVALID_BODY) m_ctx.physics->DestroyBody(m_boxBody);
        if (m_floorBody != INVALID_BODY) m_ctx.physics->DestroyBody(m_floorBody);
    }

    if (m_ctx.scene) {
        if (m_boxEntity   != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_boxEntity);
        if (m_floorEntity != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_floorEntity);
    }

    m_floorBody   = INVALID_BODY;
    m_boxBody     = INVALID_BODY;
    m_floorEntity = INVALID_ENTITY;
    m_boxEntity   = INVALID_ENTITY;

    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    m_state.score += 1;

    // Note: FlushPending for both registries is handled by EditorApp before
    // BeginOffscreen to guarantee the GPU is idle before destroying handles.

    // Step physics
    if (m_ctx.physics) m_ctx.physics->Step(deltaTime);

    // Sync physics ↔ scene, respecting inspector edits.
    // If the scene entity's transform differs from the last value physics returned,
    // the user edited it in the inspector → push the change into the physics body
    // instead of overwriting it. Otherwise, physics drives the scene as normal.
    if (m_ctx.physics && m_ctx.scene && m_boxBody != INVALID_BODY && m_boxEntity != INVALID_ENTITY) {
        vec3 scenePos = {}, sceneRot = {}, sceneScale = {1.f, 1.f, 1.f};
        m_ctx.scene->GetLocalTransform(m_boxEntity, &scenePos, &sceneRot, &sceneScale);

        const bool posEdited = (scenePos.x != m_state.playerX  ||
                                scenePos.y != m_state.playerY  ||
                                scenePos.z != m_state.playerZ);
        const bool rotEdited = (sceneRot.x != m_state.lastPhysRX ||
                                sceneRot.y != m_state.lastPhysRY ||
                                sceneRot.z != m_state.lastPhysRZ);

        if (posEdited || rotEdited) {
            // Inspector edit detected — teleport the body and zero its velocity
            m_ctx.physics->SetTransform(m_boxBody, scenePos, sceneRot);
        }

        // Read back from physics (now updated if we just set it)
        vec3 physPos = {}, physRot = {};
        m_ctx.physics->GetTransform(m_boxBody, &physPos, &physRot);

        m_ctx.scene->SetLocalPosition(m_boxEntity, physPos);
        m_ctx.scene->SetLocalRotation(m_boxEntity, physRot);

        m_state.playerX    = physPos.x;
        m_state.playerY    = physPos.y;
        m_state.playerZ    = physPos.z;
        m_state.lastPhysRX = physRot.x;
        m_state.lastPhysRY = physRot.y;
        m_state.lastPhysRZ = physRot.z;
    }

    // Draw meshes
    if (m_ctx.renderer && m_ctx.meshRegistry) {
        const MeshHandle cubeMesh  = m_ctx.meshRegistry->Get(CUBE_MESH_PATH);
        const MeshHandle floorMesh = m_ctx.meshRegistry->Get(FLOOR_MESH_PATH);
        const TextureHandle checker = m_ctx.textureRegistry
            ? m_ctx.textureRegistry->Get(CHECKER_TEXTURE_PATH) : INVALID_TEXTURE;
        const TextureHandle gridTex = m_ctx.textureRegistry
    ? m_ctx.textureRegistry->Get(GRID_TEXTURE_PATH) : INVALID_TEXTURE;

        if (cubeMesh != INVALID_MESH && m_boxEntity != INVALID_ENTITY) {
            mat4 world;
            m_ctx.scene->GetWorldTransform(m_boxEntity, &world);
            m_ctx.renderer->DrawMesh(cubeMesh, world, Material{checker});
        }

        if (floorMesh != INVALID_MESH && m_floorEntity != INVALID_ENTITY) {
            mat4 floor_world;
            m_ctx.scene->GetWorldTransform(m_floorEntity, &floor_world);
            m_ctx.renderer->DrawMesh(floorMesh, floor_world, Material{gridTex});
        }
    }

    // ── Free-standing debug shapes ─────────────────────────────────────────
    // Not tied to any physics body or entity — immediate-mode, so they are
    // queued again every frame. Toggle with Debug > Custom Shapes.
    if (m_ctx.debugDraw) {
        m_debugTime += deltaTime;

        // World axes at the origin
        m_ctx.debugDraw->DrawLine({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}); // X red
        m_ctx.debugDraw->DrawLine({0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}); // Y green
        m_ctx.debugDraw->DrawLine({0.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}); // Z blue

        // Sphere bobbing up and down
        const float bob = sinf(m_debugTime * 2.f) * 0.5f;
        m_ctx.debugDraw->DrawSphere({3.f, 2.f + bob, 0.f}, 0.75f, {1.f, 1.f, 1.f});

        // Capsule spinning around Z
        const float spin = m_debugTime * 45.f; // degrees per second
        m_ctx.debugDraw->DrawCapsule({-3.f, 2.f, 0.f}, {0.f, 0.f, spin}, 0.4f, 0.6f, {1.f, 1.f, 0.f});

        // Box floating above the scene
        m_ctx.debugDraw->DrawBox(Math::TRS({0.f, 4.f, -3.f}, {0.f, spin, 0.f}, {0.5f, 0.25f, 0.5f}),
                                 {0.f, 1.f, 1.f});
    }
}

// Asset hot-reload

void GameModule::AssetUpdatedCallback(const void* data, void* userPtr) {
    static_cast<GameModule*>(userPtr)->OnAssetUpdated(data);
}

void GameModule::OnAssetUpdated(const void* eventData) {
    const auto* evt = static_cast<const AssetUpdatedEvent*>(eventData);
    if (m_ctx.meshRegistry)    m_ctx.meshRegistry->MarkStale(evt->path);
    if (m_ctx.textureRegistry) m_ctx.textureRegistry->MarkStale(evt->path);
}

// State

void GameModule::SaveState(StateBlob& blob) {
    static_assert(sizeof(GameState) <= StateBlob::MAX_SIZE, "GameState exceeds StateBlob capacity");
    memcpy(blob.data, &m_state, sizeof(GameState));
    blob.size = sizeof(GameState);
    printf("Game: SaveState (%u bytes) score=%d pos=(%.2f, %.2f, %.2f)\n",
           blob.size, m_state.score, m_state.playerX, m_state.playerY, m_state.playerZ);
}

void GameModule::LoadState(const StateBlob& blob) {
    if (blob.size == sizeof(GameState)) {
        memcpy(&m_state, blob.data, sizeof(GameState));
        printf("Game: LoadState score=%d pos=(%.2f, %.2f, %.2f)\n",
               m_state.score, m_state.playerX, m_state.playerY, m_state.playerZ);
    } else {
        printf("Game: LoadState size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// Factory

extern "C" __declspec(dllexport) IGameModule* CreateGame()                         { return new GameModule(); }
extern "C" __declspec(dllexport) void         DestroyGame(const IGameModule* game) { delete game; }