#pragma once

#include "reflection.hpp"

// ── Movement lab components (character test level, 2026-10-09) ────────────
// Markers for the character test level (game/assets/scenes/character_test.noxscene).
// They have no behaviour of their own: MovementLab (movement_lab.hpp) reads
// them every frame while playing and draws them with IDebugDraw.
//
//   game.LabLabel  a world-space text sign at the entity (+ offset)
//   game.LabGate   a timing gate: crossing a Start gate starts that lane's
//                  clock, crossing the Finish gate of the same lane stops it
//                  and shows the time and the average speed
//
// Labels and gates show in the Game view (its "Debug" checkbox) and the
// Scene view while playing, with Debug > Show Debug Drawing on.

struct LabLabel {
    char text[48] = "Label";
    vec4 color    = {1.f, 1.f, 1.f, 1.f};
    vec3 offset   = {0.f, 2.f, 0.f}; // from the entity's position, world axes
};
NOX_COMPONENT(LabLabel, "game.LabLabel", text, color, offset)

NOX_META(LabLabel) {
    r.Meta(&LabLabel::text).Tooltip("Text drawn at the entity while playing");
    r.Meta(&LabLabel::color).Color();
    r.Meta(&LabLabel::offset).Range(-20.f, 20.f).Tooltip("Where the text sits, from the entity's position (m)");
}

enum class LabGateRole : uint32_t { Start, Finish };
NOX_REFLECT_ENUM(LabGateRole, "Start", "Finish")

struct LabGate {
    LabGateRole role      = LabGateRole::Start;
    int32_t     lane      = 1;    // a Start and a Finish with the same lane form one timed run
    float       halfWidth = 1.5f; // m to each side of the entity, along its local X
};
NOX_COMPONENT(LabGate, "game.LabGate", role, lane, halfWidth)

NOX_META(LabGate) {
    r.Meta(&LabGate::role).Tooltip("Start starts the lane's clock, Finish stops it");
    r.Meta(&LabGate::lane).Range(1.f, 99.f);
    r.Meta(&LabGate::halfWidth).Range(0.1f, 50.f).Tooltip("Half the gate's width (m), along the entity's local X");
}