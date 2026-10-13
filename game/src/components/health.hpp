#pragma once

#include "reflection.hpp"

// ── game.Health ────────────────────────────────────────────────────────────
// The first game-defined component (Phase 17). Declared here, registered from
// GameModule::Init, never mentioned by engine or editor code.
//
// Every header in game/src/components/ is compiled into game.dll
// automatically (a generated .cpp includes them all, see game/CMakeLists.txt),
// so this file is all a component needs. Gameplay code that uses Health
// includes it like any header.
//
// r.Icon("heart") gives it an icon in the editor's Scene Tree and Inspector,
// with no editor change: the name is looked up in the editor's icon table.

struct Health {
    float current      = 100.f;
    float max          = 100.f;
    bool  invulnerable = false;
};
NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)

NOX_META(Health) {
    r.Icon("heart");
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