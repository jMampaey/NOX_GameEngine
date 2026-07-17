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

    // Create named materials and assign them to entities
    if (m_ctx.materialRegistry) {
        const TextureHandle checker = m_ctx.textureRegistry
            ? m_ctx.textureRegistry->Get(CHECKER_TEXTURE_PATH) : INVALID_TEXTURE;
        const TextureHandle gridTex = m_ctx.textureRegistry
            ? m_ctx.textureRegistry->Get(GRID_TEXTURE_PATH) : INVALID_TEXTURE;

        m_boxMaterial   = m_ctx.materialRegistry->Create("Box",   Material{checker});
        m_floorMaterial = m_ctx.materialRegistry->Create("Floor", Material{gridTex});

        if (m_ctx.scene) {
            if (m_boxEntity   != INVALID_ENTITY) m_ctx.scene->SetMaterial(m_boxEntity,   m_boxMaterial);
            if (m_floorEntity != INVALID_ENTITY) m_ctx.scene->SetMaterial(m_floorEntity, m_floorMaterial);
        }
    }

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

    if (m_ctx.materialRegistry) {
        m_ctx.materialRegistry->Destroy(m_boxMaterial);
        m_ctx.materialRegistry->Destroy(m_floorMaterial);
        m_boxMaterial   = INVALID_MATERIAL;
        m_floorMaterial = INVALID_MATERIAL;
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

    // Sync physics transform into scene — with inspector edit detection.
    // If the scene position was changed externally (e.g. via the inspector) since
    // the last physics step, push the new position into the physics body so the
    // simulation continues from the correct location.
    if (m_ctx.physics && m_ctx.scene && m_boxBody != INVALID_BODY && m_boxEntity != INVALID_ENTITY) {
        // Read what the scene currently says — may have been edited by inspector
        vec3 scenePos = {}, sceneRot = {}, sceneScale = {};
        m_ctx.scene->GetLocalTransform(m_boxEntity, &scenePos, &sceneRot, &sceneScale);

        // Compare against the last position physics reported
        constexpr float k_epsilon = 1e-4f;
        const bool inspectorMoved =
            fabsf(scenePos.x - m_state.lastPhysX) > k_epsilon ||
            fabsf(scenePos.y - m_state.lastPhysY) > k_epsilon ||
            fabsf(scenePos.z - m_state.lastPhysZ) > k_epsilon;

        if (inspectorMoved) {
            // Inspector moved the entity — teleport the physics body to match
            m_ctx.physics->SetTransform(m_boxBody, scenePos, sceneRot);
        }

        // Step physics from the (possibly updated) position
        m_ctx.physics->Step(deltaTime);

        // Read back what physics settled on and push it into the scene
        vec3 pos = {}, rot = {};
        m_ctx.physics->GetTransform(m_boxBody, &pos, &rot);
        m_ctx.scene->SetLocalPosition(m_boxEntity, pos);
        m_ctx.scene->SetLocalRotation(m_boxEntity, rot);

        // Remember this for next frame's comparison
        m_state.playerX   = pos.x;
        m_state.playerY   = pos.y;
        m_state.playerZ   = pos.z;
        m_state.lastPhysX = pos.x;
        m_state.lastPhysY = pos.y;
        m_state.lastPhysZ = pos.z;
    } else {
        // No physics — step anyway if available
        if (m_ctx.physics) m_ctx.physics->Step(deltaTime);
    }

    // Draw meshes — resolve material per entity from the registry
    if (m_ctx.renderer && m_ctx.meshRegistry) {
        const MeshHandle cubeMesh  = m_ctx.meshRegistry->Get(CUBE_MESH_PATH);
        const MeshHandle floorMesh = m_ctx.meshRegistry->Get(FLOOR_MESH_PATH);

        if (cubeMesh != INVALID_MESH && m_ctx.scene) {
            MaterialHandle mh = INVALID_MATERIAL;
            uint32_t tintOverride = 0xFFFFFFFF;
            m_ctx.scene->GetMaterial(m_boxEntity, &mh, &tintOverride);

            Material mat = m_ctx.materialRegistry
                ? m_ctx.materialRegistry->Resolve(mh) : Material{};
            mat.tint = Math::CombineTint(mat.tint, tintOverride);

            mat4 world = Math::TRS(
                {m_state.playerX, m_state.playerY, m_state.playerZ},
                {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
            m_ctx.renderer->DrawMesh(cubeMesh, world, mat);
        }

        if (floorMesh != INVALID_MESH && m_ctx.scene) {
            MaterialHandle mh = INVALID_MATERIAL;
            uint32_t tintOverride = 0xFFFFFFFF;
            m_ctx.scene->GetMaterial(m_floorEntity, &mh, &tintOverride);

            Material mat = m_ctx.materialRegistry
                ? m_ctx.materialRegistry->Resolve(mh) : Material{};
            mat.tint = Math::CombineTint(mat.tint, tintOverride);

            mat4 floor_world = Math::TRS({0.f, -1.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
            m_ctx.renderer->DrawMesh(floorMesh, floor_world, mat);
        }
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