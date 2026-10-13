# Nox Engine {#mainpage}

Nox is a modular C++20 game engine with a Direct3D 12 renderer and a full
editor, built for a hack & slash game.

## Architecture

Every subsystem is a separate DLL loaded at runtime, exposed through a pure
abstract interface in `shared/include/`:

| Interface     | Module            | Responsibility                          |
|---------------|-------------------|-----------------------------------------|
| IRenderer     | engine.renderer   | Direct3D 12 rendering, views, meshes    |
| IPhysics      | engine.physics    | Jolt Physics bodies, queries, characters|
| IAudio        | engine.audio      | miniaudio playback, 3D sound            |
| IInput        | engine.input      | Actions, bindings, contexts, gamepad    |
| IPlatform     | engine.platform   | Window and raw OS input                 |
| IScene        | engine.scene      | EnTT entities and components            |
| IScripting    | engine.scripting  | game.dll loading and hot reload         |
| IDebugDraw    | engine.debugdraw  | Debug shapes, labels, physics overlay   |
| IGameModule   | game.dll          | The game itself                         |

All of them derive from IModule. See @ref modules for how the targets link together.

## Where to start

- **Writing game code:** IGameModule and GameContext
- **Reading input:** IInput
- **Drawing debug shapes:** IDebugDraw