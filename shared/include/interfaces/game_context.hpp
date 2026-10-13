#pragma once

#include "i_scene.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_renderer.hpp"
#include "i_debug_draw.hpp"
#include "i_input.hpp"
#include "event_bus.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "material_registry.hpp"
#include "component_registry.hpp"

/// @file
/// The engine services handed to game.dll.

/// Engine services passed to game.dll in IGameModule::Init.
///
/// Gives gameplay code access to engine subsystems without coupling game.dll
/// to any concrete engine types, only the pure abstract interfaces.
///
/// ## DLL boundary rules
/// - Members point to engine-owned objects: pure abstract interfaces, plus
///   the registries (header-only / POD-based, main thread only).
/// - The struct itself is POD, safe to pass by const reference.
/// - game.dll may store the context. The engine guarantees every pointer stays
///   valid from Init until Shutdown returns, and passes a fresh context to
///   Init after every hot reload. Don't keep it past Shutdown.
///
/// ## Components
/// #components is the engine's ComponentRegistry. game.dll registers its own
/// components into it from Init:
/// @code
/// RegisterAllComponents(*ctx.components, ComponentOwner::Game);
/// @endcode
/// Those entries point into game.dll's memory, so the engine removes them
/// (`UnregisterAllOwnedBy(ComponentOwner::Game)`) every time it unloads the
/// DLL: on UnloadGame, before a hot reload swaps it, and when Init fails. Game
/// code never unregisters by hand. May be nullptr in tests that pass
/// `GameContext{}`, so check before registering.
///
/// ## Input
/// #input works with actions, never keys:
/// @code
/// if (ctx.input->Pressed(InputAction("Jump"))) ...
/// @endcode
/// The host updates it once per frame before the game's Update; read it in
/// Update, not in a fixed physics step. In the editor it only answers while
/// playing. Game code doesn't define actions: they come from the project's
/// settings.
///
/// ## Validation
/// Every host (editor, game.exe) checks the context with FirstMissing() before
/// handing it to game.dll, so a pointer a host forgot to fill is an error at
/// startup instead of a crash in game code. #debugDraw is optional; everything
/// else is required. Tests may still pass `GameContext{}` directly.
///
/// ## Scene ownership
/// The scene belongs to the editor: game code finds the entities it needs
/// (IScene::FindEntityByName) instead of creating them, and its Update only
/// runs while the editor is in Play mode.
struct GameContext {
    IScene*            scene            = nullptr; ///< Entities and components.
    IPhysics*          physics          = nullptr; ///< Physics world.
    IAudio*            audio            = nullptr; ///< Sound playback.
    IRenderer*         renderer         = nullptr; ///< Renderer.
    EventBus*          eventBus         = nullptr; ///< Engine-wide events.
    MeshRegistry*      meshRegistry     = nullptr; ///< Loaded meshes.
    TextureRegistry*   textureRegistry  = nullptr; ///< Loaded textures.
    MaterialRegistry*  materialRegistry = nullptr; ///< Loaded material assets.
    IDebugDraw*        debugDraw        = nullptr; ///< Debug shapes. Optional: may be null.
    ComponentRegistry* components       = nullptr; ///< Component descriptions; see "Components" above.
    IInput*            input            = nullptr; ///< Input actions; see "Input" above.

    /// Finds the first required pointer that is null.
    ///
    /// #debugDraw is optional and never reported.
    /// @return The member's name (e.g. "physics"), or nullptr if the context is complete.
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
        if (!input)            return "input";
        return nullptr;
    }
};