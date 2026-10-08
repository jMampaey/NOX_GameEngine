#pragma once

#include "i_debug_draw.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── DebugShowcase ──────────────────────────────────────────────────────────
// The debug-draw demo: every IDebugDraw primitive, animated, with timed shapes
// to check durations. An editor tool for checking the engine's debug drawing —
// not gameplay, so it lives here rather than in game.dll, and runs in Edit
// mode as well as Play mode.
//
// Runs only in a scene with a Debug Showcase entity (IScene::FindDebugShowcase,
// Inspector > Debug Showcase), laid out around that entity. Once per frame,
// before IDebugDraw::Render (which draws and ages the queued shapes):
//
//   debugShowcase.Update(scene, debugDraw, dt);
//
// Toggle what's visible with Debug > Custom Shapes / Labels.
class DebugShowcase {
public:
    void Update(IScene* scene, IDebugDraw* debugDraw, float deltaTime);

private:
    // The demo itself, around `origin` (designed for a floor spanning -10..10
    // on X and Z around it)
    void Draw(IScene* scene, IDebugDraw* dd, float deltaTime, const vec3& origin);

    // Animation state (restarting it is harmless)
    float m_time       = 0.f;
    float m_spawnTimer = 0.f; // spawns the timed-shape demo once per second
    float m_trailTimer = 0.f; // drops a trail marker every 0.05 s
};