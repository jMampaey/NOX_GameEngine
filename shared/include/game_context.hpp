#pragma once

// ── game_context.hpp ───────────────────────────────────────────────────────
//
// POD struct passed from engine to game.dll on Init.
// Gives gameplay code access to engine subsystems without coupling game.dll
// to any concrete engine types - only the pure abstract interfaces.
//
// DLL boundary rules:
//   - All members are pointers to pure abstract interfaces (stable ABI)
//   - The struct itself is POD - safe to pass by const reference
//   - game.dll must never store the context beyond the Init call lifetime
//   - the engine owns all pointed-to objects

#include "i_scene.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_renderer.hpp"
#include "i_debug_draw.hpp"
#include "event_bus.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"

struct GameContext {
    IScene*           scene            = nullptr;
    IPhysics*         physics          = nullptr;
    IAudio*           audio            = nullptr;
    IRenderer*        renderer         = nullptr;
    EventBus*         eventBus         = nullptr;
    MeshRegistry*     meshRegistry     = nullptr;
    TextureRegistry*  textureRegistry  = nullptr;
    MaterialRegistry* materialRegistry = nullptr;
    IDebugDraw*       debugDraw        = nullptr;
};