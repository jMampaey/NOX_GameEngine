#pragma once

#include "game_context.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

// ── MovementLab (character test level, 2026-10-09) ─────────────────────────
// Live measurements of the player's movement, drawn with IDebugDraw while
// playing. Works in any scene with an entity named "Player" that has a
// nox.CharacterController; the character test level adds signs and timing
// gates (game.LabLabel, game.LabGate).
//
// What it shows:
//   - above the player: horizontal speed, vertical speed, ground state, air
//     time and the jump count
//   - arrows: actual velocity (white) and requested moveVelocity (cyan)
//   - the ground under the feet: a ray down, the surface normal and its
//     slope in degrees (green walkable, red steeper than maxSlope)
//   - a trail of the last few seconds: green on the ground, orange in the air
//   - every jump: take-off, apex (height gained) and landing (distance, air
//     time), kept on screen for a few seconds
//   - signs (game.LabLabel) and timing gates (game.LabGate) with the last
//     time and average speed per lane
//
// Debug output only: nothing in the scene is changed. Needs Debug > Show
// Debug Drawing (and the Game view's "Debug" checkbox to see it there).

class MovementLab {
public:
    // Once per game Update (Play mode only). No-op without a debug draw
    // module, a scene or a player.
    void Update(const GameContext& ctx, float deltaTime);

    // Forget everything measured (Play started again, scene replaced)
    void Reset();

private:
    struct TrailPoint {
        vec3 position;
        bool grounded;
    };

    struct LaneState {
        bool  running   = false;
        float startTime = 0.f;
        bool  hasResult = false;
        float time      = 0.f; // s
        float distance  = 0.f; // m, start gate to finish gate
    };

    struct GatePass {
        float side  = 0.f; // signed distance in front of the gate, last frame
        bool  known = false;
    };

    void UpdatePlayer(const GameContext& ctx, EntityID player, float deltaTime);
    void DrawSigns(const GameContext& ctx) const;
    void UpdateGates(const GameContext& ctx, const vec3& feet);

    float m_time      = 0.f;
    bool  m_announced = false; // logged that it runs (and enabled debug drawing) once

    // Player
    bool     m_hasPrevious  = false;
    vec3     m_lastFeet     = {};
    bool     m_wasGrounded  = true;
    vec3     m_takeOff      = {};
    float    m_takeOffTime  = 0.f;
    float    m_apexY        = 0.f;
    vec3     m_apex         = {};
    float    m_airTime      = 0.f;
    uint32_t m_jumps        = 0;
    float    m_topSpeed     = 0.f;
    std::vector<TrailPoint> m_trail; // ring buffer
    size_t   m_trailNext    = 0;
    float    m_trailTimer   = 0.f;

    // Gates, by lane and by gate entity
    std::unordered_map<int32_t, LaneState>   m_lanes;
    std::unordered_map<EntityID, GatePass>   m_gates;
};