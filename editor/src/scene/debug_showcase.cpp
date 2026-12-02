#include "debug_showcase.hpp"

#include "math.hpp"

#include <cmath>

void DebugShowcase::Update(IScene* scene, IDebugDraw* debugDraw, const float deltaTime) {
    if (!scene || !debugDraw) return;

    // Only in a scene that asks for it: an entity with the Debug Showcase
    // marker (Inspector > Debug Showcase), e.g. debug_showcase.noxscene
    const EntityID showcase = scene->FindDebugShowcase();
    if (showcase == INVALID_ENTITY) return;

    // Laid out around the marker entity, so the gizmo moves the whole demo
    mat4 world;
    scene->GetWorldTransform(showcase, &world);
    Draw(scene, debugDraw, deltaTime, {world.m[3][0], world.m[3][1], world.m[3][2]});
}

void DebugShowcase::Draw(IScene* scene, IDebugDraw* dd, const float deltaTime, const vec3& origin) {
    // ── Free-standing debug shapes ─────────────────────────────────────────
    // Not tied to any physics body — immediate-mode, so queued again every
    // frame unless given a duration. Toggle with Debug > Custom Shapes / Labels.
    //
    // Layout (top-down, relative to `origin`, the showcase entity's position;
    // designed for a floor spanning -10..10 on X and Z around it):
    //
    //   z = -7   Sphere    Capsule   Cylinder   Cone      Box
    //   z =  0   Trail                [the "Box" entity: ring, arc, arrow]  Swing
    //   z = +7   AABB      Path      Axes       Swept     Swept
    //                                           sphere    capsule
    //            x = -8    x = -4    x = 0      x = 4     x = 8
    {
        m_time += deltaTime;

        const vec3  white  = {1.f, 1.f, 1.f};
        const vec3  yellow = {1.f, 1.f, 0.f};
        const vec3  cyan   = {0.f, 1.f, 1.f};
        const vec3  red    = {1.f, 0.3f, 0.3f};
        const vec3  purple = {0.6f, 0.4f, 1.f};
        const vec3  grey   = {0.7f, 0.7f, 0.7f};
        const vec3  up     = {0.f, 1.f, 0.f};
        const float spin   = m_time * 45.f; // degrees per second

        constexpr float backRow  = -7.f;
        constexpr float frontRow =  7.f;
        constexpr float nameY    =  2.8f; // height of the station name labels

        // Name label floating above a station
        auto stationName = [&](const float x, const float z, const char* name) {
            dd->DrawLabel(origin + vec3{x, nameY, z}, name, grey);
        };

        // Ground grid just above the floor, hidden behind geometry
        dd->DrawGrid(origin + vec3{0.f, -0.49f, 0.f}, 1.f, 10, {0.35f, 0.35f, 0.35f}, {.depthTest = true});

        // ── Centre: the scene's "Box" entity ───────────────────────────────
        // Looked up by name: the ring, arc and arrow follow the entity called "Box"
        const EntityID box = scene->FindEntityByName("Box");
        if (box != INVALID_ENTITY) {
            vec3 boxPos, boxRot, boxScale;
            scene->GetLocalTransform(box, &boxPos, &boxRot, &boxScale);

            dd->DrawAxes(Math::TRS(boxPos, boxRot, {1.f, 1.f, 1.f}), 1.f);
            dd->DrawCircle({boxPos.x, -0.45f, boxPos.z}, up, 1.f, cyan);

            const float swing  = spin * Math::TO_RAD;
            const vec3  facing = {sinf(swing), 0.f, cosf(swing)};
            dd->DrawArc(boxPos, up, facing, 2.f, 90.f, red);
            dd->DrawArrow(boxPos, boxPos + facing * 2.5f, red);
            dd->DrawLabel(boxPos + vec3{0.f, 1.2f, 0.f}, "Box", white);
        }

        // ── Back row ───────────────────────────────────────────────────────
        const float bob = sinf(m_time * 2.f) * 0.5f;
        dd->DrawSphere(origin + vec3{-8.f, 1.f + bob, backRow}, 0.75f, white);
        stationName(-8.f, backRow, "Sphere");

        dd->DrawCapsule(origin + vec3{-4.f, 1.2f, backRow}, {0.f, 0.f, spin}, 0.4f, 0.6f, yellow);
        stationName(-4.f, backRow, "Capsule");

        dd->DrawCylinder(origin + vec3{0.f, 0.5f, backRow}, {0.f, 0.f, 0.f}, 0.6f, 1.f, cyan);
        stationName(0.f, backRow, "Cylinder");

        dd->DrawCone(origin + vec3{2.5f, 1.f, backRow}, {1.f, 0.f, 0.f}, 3.f, 25.f, yellow);
        stationName(4.f, backRow, "Cone");

        dd->DrawBox(Math::TRS(origin + vec3{8.f, 1.f, backRow}, {0.f, spin, 0.f}, {0.6f, 0.4f, 0.6f}), cyan);
        stationName(8.f, backRow, "Box");

        // ── Front row ──────────────────────────────────────────────────────
        dd->DrawAABB(origin + vec3{-9.f, -0.5f, frontRow - 1.f}, origin + vec3{-7.f, 1.f, frontRow + 1.f}, white);
        stationName(-8.f, frontRow, "AABB");

        // Patrol path with waypoint markers
        const vec3 path[4] = {
            origin + vec3{-5.f, -0.4f, frontRow - 1.f}, origin + vec3{-3.f, -0.4f, frontRow - 1.f},
            origin + vec3{-3.f, -0.4f, frontRow + 1.f}, origin + vec3{-5.f, -0.4f, frontRow + 1.f},
        };
        dd->DrawPolyline(path, 4, true, purple);
        for (const vec3& waypoint : path) dd->DrawPoint(waypoint, 0.15f, white);
        stationName(-4.f, frontRow, "Path + points");

        dd->DrawAxes(Math::TRS(origin + vec3{0.f, 0.5f, frontRow}, {0.f, spin, 0.f}, {1.f, 1.f, 1.f}), 1.2f);
        stationName(0.f, frontRow, "Axes");

        stationName(4.f, frontRow, "Swept sphere");
        stationName(8.f, frontRow, "Swept capsule");

        // ── Timed shapes ───────────────────────────────────────────────────
        // Blink: queued ONCE per second with a 0.5 s duration, so they should be
        // visible for half a second, then gone for half a second. If they only
        // flash for a single frame, durations are not being honoured.
        m_spawnTimer += deltaTime;
        if (m_spawnTimer >= 1.f) {
            m_spawnTimer = 0.f;

            // Diagonal sweep: moves along X, Y and Z at once
            const vec3 sphereFrom = origin + vec3{3.f, 0.2f, frontRow - 1.f};
            const vec3 sphereTo   = origin + vec3{5.f, 1.4f, frontRow + 1.f};
            dd->DrawSweptSphere(sphereFrom, sphereTo, 0.3f, red, {.duration = 0.5f});
            dd->DrawLabel(sphereTo + vec3{0.f, 0.7f, 0.f}, "hit!", red, {.duration = 0.5f});

            // Diagonal sweep that also rotates on every axis
            const vec3 capsuleFrom = origin + vec3{7.f, 1.f, frontRow - 1.f};
            const vec3 capsuleTo   = origin + vec3{9.f, 0.6f, frontRow + 1.f};
            dd->DrawSweptCapsule(capsuleFrom, {0.f, 0.f, 70.f}, capsuleTo, {40.f, 90.f, -30.f},
                                 0.25f, 0.4f, yellow, {.duration = 0.5f});
            dd->DrawLabel(capsuleTo + vec3{0.f, 1.f, 0.f}, "hit!", yellow, {.duration = 0.5f});
        }

        // Trail: a point orbits the station and drops a marker every 0.05 s that
        // lives for 1 s, leaving a tail about a third of the circle long. A full
        // ring means shapes never expire; no tail means they expire immediately.
        const vec3  trailCenter = origin + vec3{-7.f, 1.f, 0.f};
        const float orbit       = m_time * 2.f; // radians per second
        const vec3  head        = trailCenter + vec3{cosf(orbit), 0.f, sinf(orbit)} * 1.2f;
        dd->DrawSphere(head, 0.15f, white); // the head itself is a one-frame shape

        m_trailTimer += deltaTime;
        if (m_trailTimer >= 0.05f) {
            m_trailTimer = 0.f;
            dd->DrawPoint(head, 0.1f, cyan, {.duration = 1.f});
        }
        stationName(-7.f, 0.f, "Trail (timed)");

        // Swing: a rotating swept capsule drawn every frame so it can be inspected.
        // The end pose sways back and forth; each Euler component changes by
        // less than 180 degrees, as DrawSweptCapsule requires.
        const float sway = sinf(m_time) * 80.f;
        dd->DrawSweptCapsule(origin + vec3{6.f, 1.f, -1.f}, {0.f, 0.f, 60.f},
                             origin + vec3{8.f, 1.5f, 1.f}, {sway * 0.5f, sway, -60.f},
                             0.2f, 0.5f, {1.f, 0.6f, 0.2f});
        stationName(7.f, 0.f, "Swing (rotating sweep)");
    }
}