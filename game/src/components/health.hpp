#pragma once

#include "reflection.hpp"

// ── game.Health ────────────────────────────────────────────────────────────
// The first game-defined component (Phase 17). Declared here, registered from
// GameModule::Init, never mentioned by engine or editor code.
//
// A component header must be included by at least one .cpp of game.dll —
// NOX_COMPONENT adds the component to game.dll's list when that translation
// unit is initialised. game_module.cpp includes every component header.

struct Health {
    float current      = 100.f;
    float max          = 100.f;
    bool  invulnerable = false;
};
NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)

NOX_META(Health) {
    r.Meta(&Health::current).Range(0.f, 100000.f);
    r.Meta(&Health::max).Range(1.f, 100000.f).Tooltip("Maximum hit points");
    r.Validate([](const Health& h, ValidationError& e) {
        if (h.current > h.max) {
            e.Set("current must not exceed max");
            return false;
        }
        return true;
    });
}