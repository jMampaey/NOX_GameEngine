#pragma once

#include "i_game_plugin.hpp"
#include "plugin_loader.hpp"

// ── GamePlugins ────────────────────────────────────────────────────────────
//
// The plugin DLLs in game_plugins/ next to nox_game.exe, only loaded with
// --plugins. How to write one: i_game_plugin.hpp. The editor's counterpart is
// EditorPlugins. The exported functions have other names there, so a DLL in
// the wrong folder is refused.

struct GamePluginTraits {
    using Plugin   = IGamePlugin;
    using Context  = GamePluginContext;
    using LogLevel = GamePluginLogLevel;

    static constexpr const char* kKind       = "Nox game plugin";
    static constexpr const char* kCreate     = "CreateGamePlugin";
    static constexpr const char* kDestroy    = "DestroyGamePlugin";
    static constexpr const char* kGetVersion = "GetGamePluginApiVersion";
    static constexpr uint32_t    kVersion    = NOX_GAME_PLUGIN_API_VERSION;
};

using GamePlugins = PluginLoader<GamePluginTraits>;