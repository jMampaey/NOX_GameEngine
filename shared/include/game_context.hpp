#pragma once

// ── game_context.hpp ───────────────────────────────────────────────────────
//
// POD struct passed from engine to game.dll on Init.
// Gives gameplay code access to engine subsystems without coupling game.dll
// to any concrete engine types - only the pure abstract interfaces.
//
// DLL boundary rules:
//   - Members are pointers to engine-owned objects: pure abstract interfaces,
//     plus the registries (header-only / POD-based, main thread only)
//   - The struct itself is POD - safe to pass by const reference
//   - game.dll MAY store the context (GameModule does). The engine guarantees
//     every pointer stays valid from Init until Shutdown returns, and passes a
//     fresh context to Init after every hot reload. Don't keep it past Shutdown.
//   - the engine owns all pointed-to objects
//
// Since Phase 14 the scene belongs to the editor: game code finds the
// entities it needs (IScene::FindEntityByName) instead of creating them, and
// its Update only runs while the editor is in Play mode.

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