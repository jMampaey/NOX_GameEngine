#include "game_module.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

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

    // Load meshes and textures via registries (by AssetID — the registries
    // know the cooked folder and check the ID in each cooked file's header)
    if (m_ctx.meshRegistry && m_ctx.renderer) {
        m_ctx.meshRegistry->Load(CUBE_MESH,  m_ctx.renderer);
        m_ctx.meshRegistry->Load(FLOOR_MESH, m_ctx.renderer);
    }
    if (m_ctx.textureRegistry && m_ctx.renderer) {
        m_ctx.textureRegistry->Load(CHECKER_TEXTURE, m_ctx.renderer);
        m_ctx.textureRegistry->Load(GRID_TEXTURE,    m_ctx.renderer);
        m_lastCheckerTex = m_ctx.textureRegistry->Get(CHECKER_TEXTURE);
        m_lastGridTex    = m_ctx.textureRegistry->Get(GRID_TEXTURE);
    }

    // Create shared materials and assign them to the demo entities.
    // The inspector can reassign or tint these per entity afterwards.
    if (m_ctx.materialRegistry) {
        m_checkerMaterial = m_ctx.materialRegistry->Create("Checker", Material{m_lastCheckerTex});
        m_gridMaterial    = m_ctx.materialRegistry->Create("Grid",    Material{m_lastGridTex});

        if (m_ctx.scene) {
            m_ctx.scene->SetMaterial(m_boxEntity,   m_checkerMaterial);
            m_ctx.scene->SetMaterial(m_floorEntity, m_gridMaterial);
        }
    }

    // Subscribe to asset hot-reload events
    if (m_ctx.eventBus) {
        m_ctx.eventBus->Subscribe(EVENT_ASSET_UPDATED, AssetUpdatedCallback, this);
        m_ctx.eventBus->Subscribe(EVENT_ASSET_ADDED,   AssetAddedCallback,   this);
    }

    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    if (m_ctx.eventBus) {
        m_ctx.eventBus->Unsubscribe(EVENT_ASSET_UPDATED, AssetUpdatedCallback);
        m_ctx.eventBus->Unsubscribe(EVENT_ASSET_ADDED,   AssetAddedCallback);
    }

    // Destroy only the materials this module created. Materials made in the
    // editor's material library belong to the editor and survive a game reload.
    if (m_ctx.materialRegistry) {
        m_ctx.materialRegistry->Destroy(m_checkerMaterial);
        m_ctx.materialRegistry->Destroy(m_gridMaterial);
    }

    // Unload only the assets this module loaded — the registries are owned by
    // the editor and must not be fully shut down here. Calling Shutdown() on a
    // registry from game.dll would destroy assets the editor loaded independently
    // and is not this module's responsibility.
    if (m_ctx.meshRegistry && m_ctx.renderer) {
        m_ctx.meshRegistry->Unload(CUBE_MESH,  m_ctx.renderer);
        m_ctx.meshRegistry->Unload(FLOOR_MESH, m_ctx.renderer);
    }
    if (m_ctx.textureRegistry && m_ctx.renderer) {
        m_ctx.textureRegistry->Unload(CHECKER_TEXTURE, m_ctx.renderer);
        m_ctx.textureRegistry->Unload(GRID_TEXTURE,    m_ctx.renderer);
    }

    if (m_ctx.physics) {
        if (m_boxBody   != INVALID_BODY) m_ctx.physics->DestroyBody(m_boxBody);
        if (m_floorBody != INVALID_BODY) m_ctx.physics->DestroyBody(m_floorBody);
    }

    if (m_ctx.scene) {
        if (m_boxEntity   != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_boxEntity);
        if (m_floorEntity != INVALID_ENTITY) m_ctx.scene->DestroyEntity(m_floorEntity);
    }

    m_floorBody       = INVALID_BODY;
    m_boxBody         = INVALID_BODY;
    m_floorEntity     = INVALID_ENTITY;
    m_boxEntity       = INVALID_ENTITY;
    m_checkerMaterial = INVALID_MATERIAL;
    m_gridMaterial    = INVALID_MATERIAL;
    m_lastCheckerTex  = INVALID_TEXTURE;
    m_lastGridTex     = INVALID_TEXTURE;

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

    // Keep materials pointing at live texture handles after a texture hot-reload
    SyncMaterialTextures();

    // Draw meshes — material comes from the entity's MaterialComponent
    if (m_ctx.renderer && m_ctx.meshRegistry && m_ctx.scene) {
        auto drawEntity = [&](const EntityID entity, const MeshHandle mesh) {
            if (mesh == INVALID_MESH || entity == INVALID_ENTITY) return;
            mat4 world;
            m_ctx.scene->GetWorldTransform(entity, &world);
            m_ctx.renderer->DrawMesh(mesh, world, ResolveEntityMaterial(entity));
        };

        drawEntity(m_boxEntity,   m_ctx.meshRegistry->Get(CUBE_MESH));
        drawEntity(m_floorEntity, m_ctx.meshRegistry->Get(FLOOR_MESH));
    }

    // ── Free-standing debug shapes ─────────────────────────────────────────
    // Not tied to any physics body — immediate-mode, so queued again every
    // frame unless given a duration. Toggle with Debug > Custom Shapes / Labels.
    //
    // Layout (top-down, floor spans -10..10 on X and Z):
    //
    //   z = -7   Sphere    Capsule   Cylinder   Cone      Box
    //   z =  0   Trail                [physics box: ring, arc, arrow]     Swing
    //   z = +7   AABB      Path      Axes       Swept     Swept
    //                                           sphere    capsule
    //            x = -8    x = -4    x = 0      x = 4     x = 8
    if (m_ctx.debugDraw) {
        IDebugDraw* dd = m_ctx.debugDraw;
        m_debugTime += deltaTime;

        const vec3  white  = {1.f, 1.f, 1.f};
        const vec3  yellow = {1.f, 1.f, 0.f};
        const vec3  cyan   = {0.f, 1.f, 1.f};
        const vec3  red    = {1.f, 0.3f, 0.3f};
        const vec3  purple = {0.6f, 0.4f, 1.f};
        const vec3  grey   = {0.7f, 0.7f, 0.7f};
        const vec3  up     = {0.f, 1.f, 0.f};
        const float spin   = m_debugTime * 45.f; // degrees per second

        constexpr float backRow  = -7.f;
        constexpr float frontRow =  7.f;
        constexpr float nameY    =  2.8f; // height of the station name labels

        // Name label floating above a station
        auto stationName = [&](const float x, const float z, const char* name) {
            dd->DrawLabel({x, nameY, z}, name, grey);
        };

        // Ground grid just above the floor, hidden behind geometry
        dd->DrawGrid({0.f, -0.49f, 0.f}, 1.f, 10, {0.35f, 0.35f, 0.35f}, {.depthTest = true});

        // ── Centre: physics box ────────────────────────────────────────────
        const vec3 boxPos = {m_state.playerX, m_state.playerY, m_state.playerZ};
        const vec3 boxRot = {m_state.lastPhysRX, m_state.lastPhysRY, m_state.lastPhysRZ};
        dd->DrawAxes(Math::TRS(boxPos, boxRot, {1.f, 1.f, 1.f}), 1.f);
        dd->DrawCircle({boxPos.x, -0.45f, boxPos.z}, up, 1.f, cyan);

        const float swing  = spin * Math::TO_RAD;
        const vec3  facing = {sinf(swing), 0.f, cosf(swing)};
        dd->DrawArc(boxPos, up, facing, 2.f, 90.f, red);
        dd->DrawArrow(boxPos, boxPos + facing * 2.5f, red);
        dd->DrawLabel(boxPos + vec3{0.f, 1.2f, 0.f}, "Physics box", white);

        // ── Back row ───────────────────────────────────────────────────────
        const float bob = sinf(m_debugTime * 2.f) * 0.5f;
        dd->DrawSphere({-8.f, 1.f + bob, backRow}, 0.75f, white);
        stationName(-8.f, backRow, "Sphere");

        dd->DrawCapsule({-4.f, 1.2f, backRow}, {0.f, 0.f, spin}, 0.4f, 0.6f, yellow);
        stationName(-4.f, backRow, "Capsule");

        dd->DrawCylinder({0.f, 0.5f, backRow}, {0.f, 0.f, 0.f}, 0.6f, 1.f, cyan);
        stationName(0.f, backRow, "Cylinder");

        dd->DrawCone({2.5f, 1.f, backRow}, {1.f, 0.f, 0.f}, 3.f, 25.f, yellow);
        stationName(4.f, backRow, "Cone");

        dd->DrawBox(Math::TRS({8.f, 1.f, backRow}, {0.f, spin, 0.f}, {0.6f, 0.4f, 0.6f}), cyan);
        stationName(8.f, backRow, "Box");

        // ── Front row ──────────────────────────────────────────────────────
        dd->DrawAABB({-9.f, -0.5f, frontRow - 1.f}, {-7.f, 1.f, frontRow + 1.f}, white);
        stationName(-8.f, frontRow, "AABB");

        // Patrol path with waypoint markers
        const vec3 path[4] = {
            {-5.f, -0.4f, frontRow - 1.f}, {-3.f, -0.4f, frontRow - 1.f},
            {-3.f, -0.4f, frontRow + 1.f}, {-5.f, -0.4f, frontRow + 1.f},
        };
        dd->DrawPolyline(path, 4, true, purple);
        for (const vec3& waypoint : path) dd->DrawPoint(waypoint, 0.15f, white);
        stationName(-4.f, frontRow, "Path + points");

        dd->DrawAxes(Math::TRS({0.f, 0.5f, frontRow}, {0.f, spin, 0.f}, {1.f, 1.f, 1.f}), 1.2f);
        stationName(0.f, frontRow, "Axes");

        stationName(4.f, frontRow, "Swept sphere");
        stationName(8.f, frontRow, "Swept capsule");

        // ── Timed shapes ───────────────────────────────────────────────────
        // Blink: queued ONCE per second with a 0.5 s duration, so they should be
        // visible for half a second, then gone for half a second. If they only
        // flash for a single frame, durations are not being honoured.
        m_debugSpawnTimer += deltaTime;
        if (m_debugSpawnTimer >= 1.f) {
            m_debugSpawnTimer = 0.f;

            // Diagonal sweep: moves along X, Y and Z at once
            const vec3 sphereFrom = {3.f, 0.2f, frontRow - 1.f};
            const vec3 sphereTo   = {5.f, 1.4f, frontRow + 1.f};
            dd->DrawSweptSphere(sphereFrom, sphereTo, 0.3f, red, {.duration = 0.5f});
            dd->DrawLabel(sphereTo + vec3{0.f, 0.7f, 0.f}, "hit!", red, {.duration = 0.5f});

            // Diagonal sweep that also rotates on every axis
            const vec3 capsuleFrom = {7.f, 1.f, frontRow - 1.f};
            const vec3 capsuleTo   = {9.f, 0.6f, frontRow + 1.f};
            dd->DrawSweptCapsule(capsuleFrom, {0.f, 0.f, 70.f}, capsuleTo, {40.f, 90.f, -30.f},
                                 0.25f, 0.4f, yellow, {.duration = 0.5f});
            dd->DrawLabel(capsuleTo + vec3{0.f, 1.f, 0.f}, "hit!", yellow, {.duration = 0.5f});
        }

        // Trail: a point orbits the station and drops a marker every 0.05 s that
        // lives for 1 s, leaving a tail about a third of the circle long. A full
        // ring means shapes never expire; no tail means they expire immediately.
        const vec3  trailCenter = {-7.f, 1.f, 0.f};
        const float orbit       = m_debugTime * 2.f; // radians per second
        const vec3  head        = trailCenter + vec3{cosf(orbit), 0.f, sinf(orbit)} * 1.2f;
        dd->DrawSphere(head, 0.15f, white); // the head itself is a one-frame shape

        m_debugTrailTimer += deltaTime;
        if (m_debugTrailTimer >= 0.05f) {
            m_debugTrailTimer = 0.f;
            dd->DrawPoint(head, 0.1f, cyan, {.duration = 1.f});
        }
        stationName(trailCenter.x, trailCenter.z, "Trail (timed)");

        // Swing: a rotating swept capsule drawn every frame so it can be inspected.
        // The end pose sways back and forth; each Euler component changes by
        // less than 180 degrees, as DrawSweptCapsule requires.
        const float sway = sinf(m_debugTime) * 80.f;
        dd->DrawSweptCapsule({6.f, 1.f, -1.f}, {0.f, 0.f, 60.f},
                             {8.f, 1.5f, 1.f}, {sway * 0.5f, sway, -60.f},
                             0.2f, 0.5f, {1.f, 0.6f, 0.2f});
        stationName(7.f, 0.f, "Swing (rotating sweep)");
    }
}

// Materials

Material GameModule::ResolveEntityMaterial(const EntityID entity) const {
    MaterialHandle handle = INVALID_MATERIAL;
    uint32_t       tint   = 0xFFFFFFFF;
    m_ctx.scene->GetMaterial(entity, &handle, &tint);

    // Resolve() returns the white fallback for INVALID_MATERIAL / destroyed handles
    Material mat = m_ctx.materialRegistry ? m_ctx.materialRegistry->Resolve(handle) : Material{};
    mat.tint = Math::CombineTint(mat.tint, tint);
    return mat;
}

void GameModule::SyncMaterialTextures() {
    if (!m_ctx.textureRegistry || !m_ctx.materialRegistry) return;

    // ── 1. Collect every handle change ─────────────────────────────────────
    struct HandleChange {
        TextureHandle from;
        TextureHandle to;
    };
    HandleChange changes[2];
    uint32_t     changeCount = 0;

    auto detect = [&](const AssetID& texture, TextureHandle& lastSeen) {
        const TextureHandle current = m_ctx.textureRegistry->Get(texture);
        if (current == lastSeen) return;

        // Only real handle swaps; a failed reload keeps the old handle anyway
        if (lastSeen != INVALID_TEXTURE && current != INVALID_TEXTURE)
            changes[changeCount++] = {lastSeen, current};
        lastSeen = current;
    };
    detect(CHECKER_TEXTURE, m_lastCheckerTex);
    detect(GRID_TEXTURE,    m_lastGridTex);

    if (changeCount == 0) return;

    // ── 2. Decide each material's new texture against the OLD handles ──────
    // Handles are reused (a new handle can equal another texture's old one),
    // so every lookup must see the state from before this sync. Collect first,
    // write after — never mutate the registry inside ForEach either.
    struct Patch {
        MaterialHandle material;
        TextureHandle  texture;
    };
    Patch    patches[MATERIAL_REGISTRY_CAPACITY];
    uint32_t patchCount = 0;

    m_ctx.materialRegistry->ForEach([&](const MaterialHandle handle, const MaterialAsset& asset) {
        for (uint32_t i = 0; i < changeCount; ++i) {
            if (asset.mat.texture != changes[i].from) continue;
            patches[patchCount++] = {handle, changes[i].to};
            break; // one match per material — its old handle names one texture
        }
    });

    // ── 3. Apply ───────────────────────────────────────────────────────────
    for (uint32_t i = 0; i < patchCount; ++i) {
        Material mat = m_ctx.materialRegistry->Resolve(patches[i].material);
        mat.texture  = patches[i].texture;
        m_ctx.materialRegistry->SetMaterial(patches[i].material, mat);
    }
}

// Asset hot-reload

void GameModule::AssetUpdatedCallback(const void* data, void* userPtr) {
    const auto* evt = static_cast<const AssetUpdatedEvent*>(data);
    static_cast<GameModule*>(userPtr)->MarkAssetStale(evt->id, evt->type);
}

void GameModule::AssetAddedCallback(const void* data, void* userPtr) {
    const auto* evt = static_cast<const AssetAddedEvent*>(data);
    static_cast<GameModule*>(userPtr)->MarkAssetStale(evt->id, evt->type);
}

void GameModule::MarkAssetStale(const AssetID id, const AssetType type) const {
    // Only the registry of the asset's type — MarkStale ignores IDs it never
    // registered, so assets this module doesn't use cost nothing
    switch (type) {
        case AssetType::Mesh:
            if (m_ctx.meshRegistry) m_ctx.meshRegistry->MarkStale(id);
            break;
        case AssetType::Texture:
            if (m_ctx.textureRegistry) m_ctx.textureRegistry->MarkStale(id);
            break;
    }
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
