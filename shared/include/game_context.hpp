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
// components (Phase 17): the engine's ComponentRegistry. game.dll registers
// its own components into it from Init with
//     RegisterAllComponents(*ctx.components, ComponentOwner::Game);
// Those entries point into game.dll's memory, so the ENGINE removes them
// (UnregisterAllOwnedBy(ComponentOwner::Game)) every time it unloads the DLL
// — on UnloadGame, before a hot reload swaps it, and when Init fails. Game
// code never unregisters by hand. May be nullptr (tests that don't need
// components pass GameContext{}); game code must check before registering.
//
// Validate (Phase 22): every host (editor, game.exe) checks the context with
// FirstMissing() before handing it to game.dll, so a pointer a host forgot to
// fill (the old materialRegistry bug) is an error at startup instead of a
// crash in game code. debugDraw is optional (the module may be missing);
// everything else is required. Tests may still pass GameContext{} directly.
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
#include "component_registry.hpp"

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
    ComponentRegistry* components      = nullptr;

    // Name of the first required pointer that is null, or nullptr if the
    // context is complete. debugDraw is optional and never reported.
    [[nodiscard]] const char* FirstMissing() const {
        if (!scene)            return "scene";
        if (!physics)          return "physics";
        if (!audio)            return "audio";
        if (!renderer)         return "renderer";
        if (!eventBus)         return "eventBus";
        if (!meshRegistry)     return "meshRegistry";
        if (!textureRegistry)  return "textureRegistry";
        if (!materialRegistry) return "materialRegistry";
        if (!components)       return "components";
        return nullptr;
    }
};