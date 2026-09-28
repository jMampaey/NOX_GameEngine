#include "game_module.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>
#include <cmath>

bool GameModule::Init(const GameContext& context) {
    m_ctx = context;
    printf("Game: Init (level %d, score %d)\n", m_state.levelIndex, m_state.score);
    return true;
}

void GameModule::Shutdown() {
    // Nothing to tear down: the scene and its assets belong to the editor
    printf("Game: Shutdown\n");
}

void GameModule::Update(const float deltaTime) {
    m_state.score += 1;
    DrawDebugDemo(deltaTime);
}

void GameModule::DrawDebugDemo(const float deltaTime) {
    // ── Free-standing debug shapes ─────────────────────────────────────────
    // Not tied to any physics body — immediate-mode, so queued again every
    // frame unless given a duration. Toggle with Debug > Custom Shapes / Labels.
    //
    // Layout (top-down, floor spans -10..10 on X and Z):
    //
    //   z = -7   Sphere    Capsule   Cylinder   Cone      Box
    //   z =  0   Trail                [the "Box" entity: ring, arc, arrow]  Swing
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

        // ── Centre: the scene's "Box" entity ───────────────────────────────
        // Looked up by name — the scene belongs to the editor now, and game
        // code finds the entities it cares about instead of creating them
        const EntityID box = m_ctx.scene ? m_ctx.scene->FindEntityByName("Box") : INVALID_ENTITY;
        if (box != INVALID_ENTITY) {
            vec3 boxPos, boxRot, boxScale;
            m_ctx.scene->GetLocalTransform(box, &boxPos, &boxRot, &boxScale);

            dd->DrawAxes(Math::TRS(boxPos, boxRot, {1.f, 1.f, 1.f}), 1.f);
            dd->DrawCircle({boxPos.x, -0.45f, boxPos.z}, up, 1.f, cyan);

            const float swing  = spin * Math::TO_RAD;
            const vec3  facing = {sinf(swing), 0.f, cosf(swing)};
            dd->DrawArc(boxPos, up, facing, 2.f, 90.f, red);
            dd->DrawArrow(boxPos, boxPos + facing * 2.5f, red);
            dd->DrawLabel(boxPos + vec3{0.f, 1.2f, 0.f}, "Box", white);
        }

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
        // Expected once after a GameState layout change (e.g. Phase 14 removed
        // the physics fields) — the old blob no longer matches
        printf("Game: LoadState size mismatch (%u vs %zu), starting fresh\n",
               blob.size, sizeof(GameState));
    }
}

// Factory

extern "C" __declspec(dllexport) IGameModule* CreateGame()                         { return new GameModule(); }
extern "C" __declspec(dllexport) void         DestroyGame(const IGameModule* game) { delete game; }
