# Nox

**A DLL-based C++20 / Direct3D 12 game engine with a full editor, built for making
third-person hack & slash games.**

![The Nox editor](docs/media/editor.png)

Nox is an engine plus editor in the spirit of Unreal, Unity and Godot, kept small
enough to read. Every subsystem is its own DLL behind a pure interface, gameplay lives
in a hot-reloadable `game.dll`, and the editor and the standalone runtime are separate
executables. It is also a learning project: every system is built to be understood,
not just to work, and its design is written down in
[`documentation/engine_design.md`](documentation/engine_design.md).

The repository includes a **sample project**: a small arena with a playable character,
a third-person camera and a melee attack, to show what the engine does and as a
starting point for your own game.

https://github.com/user-attachments/assets/05faf4a6-95a3-4364-a649-a9e750efeea1

## Features

**Editor**
- Docked Scene and Game views, Scene Tree, Inspector, Content Browser, Materials,
  Console and Performance panels.
- Move / rotate / scale gizmos, multi-selection, colliders and light ranges in the view.
- Undo / redo for every edit to the scene and materials.
- Play / Pause / Step inside the editor; Stop restores the scene.
- Drag and drop from the Content Browser; import settings per asset; a material editor.
- Project settings and preferences, generated from reflection.

**Engine**
- **Modular:** platform, input, renderer, scene, physics, audio, debug draw and
  scripting are each a DLL behind a pure interface.
- **Gameplay in `game.dll`:** hot-reloaded while the editor runs, components and their
  data kept across the reload. A new component is one header; the editor, saving and
  undo handle it through reflection.
- **Rendering (D3D12):** PBR metallic-roughness materials, depth prepass, cascaded
  shadow maps, image-based lighting from HDR skies, GPU skinning, frustum culling, ACES
  tonemapping, debug view modes, per-pass GPU timings.
- **Assets:** glTF and OBJ import, permanent UUIDs in `.meta` files, a background cooker
  with hot reload, skeletal animation with crossfades, notifies and sockets.
- **Gameplay systems:** Jolt physics with layers, triggers and collision events, a
  kinematic character controller, a third-person camera, action-based input with
  gamepad support, swept melee attacks.
- **Packaging:** one command builds a runnable game folder with only the assets its
  scenes use; broken references and assets without a recorded licence stop the build.
- **Tested:** about 1,800 doctest cases, plus soak tests that check handle counts over
  thousands of cycles.

## Getting started

**Requirements:** Windows 10/11, a Direct3D 12 GPU, Visual Studio 2022 with *Desktop
development with C++*, CMake 3.25+, Ninja, and [vcpkg](https://github.com/microsoft/vcpkg).

```powershell
# Once per machine: vcpkg
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
setx VCPKG_ROOT "C:\vcpkg"          # open a new terminal afterwards

# In a Developer PowerShell for VS 2022 (x64), from the repo root
cmake --preset debug                # first run installs every dependency through vcpkg
cmake --build --preset debug
.\build\Debug\bin\editor.exe
```

The editor opens the sample project's startup scene. Press **Play** to try it.
The first configure takes a while: vcpkg builds the dependencies.

**Without building:** download the engine package from the
[Releases](../../releases) page (if attached), unzip it and run `editor.exe`. It opens the
sample project next to it; `editor.exe --project <dir>` opens another one. Changing the
sample's gameplay code (`game.dll`) still needs the source build.

`nox.ps1` in the repo root wraps the common commands (it loads the MSVC environment
itself):

| Command | What it does |
|---|---|
| `.\nox.ps1 run` | Build and start the editor |
| `.\nox.ps1 game` | Build and start the standalone runtime, `nox_game.exe` |
| `.\nox.ps1 test` | Build and run the tests |
| `.\nox.ps1 package -Config release` | Package the sample game into `build\Release\package\game` |
| `.\nox.ps1 package -Engine -Config release` | Package the editor and sample project into `build\Release\package\engine` |

More commands and troubleshooting:
[`documentation/command_cheat_sheet.md`](documentation/command_cheat_sheet.md).

## Making a game with Nox

A game is a folder like this. The sample is one, in `game/`; yours can be anywhere:

```
MyGame/
  CMakeLists.txt          one line: nox_add_game()
  project.noxproject      project settings: startup scene, window, input, physics, rendering
  assets/                 models, textures, materials, environment maps, scenes (+ .meta files)
    ASSETS.md             origin and licence of every asset
  src/                    gameplay code, built into game.dll
    components/           one header per component
```

- **Start your own** by copying `game/` to a folder outside this repository. Run
  `nox.ps1` from that folder and it works for that game, for example
  `C:\nox\nox.ps1 run`. It gets its own build folder in Nox.
- **Build the world in the editor.** Scenes, materials and settings are files; game code
  adds behaviour, it doesn't create the level.
- **Import assets** by dropping `.gltf` / `.glb`, `.obj`, images or `.hdr` skies onto
  the Content Browser. They get a permanent UUID and are cooked in the background.
- **Add behaviour in `game.dll`.** A component is one header:

  ```cpp
  struct Health {
      float current = 100.f;
      float max     = 100.f;
  };
  NOX_COMPONENT(Health, "game.Health", current, max)
  ```

  It shows up in the Inspector, saves with the scene and supports undo, with no other
  code. Systems read and write components in `GameModule::Update`. Rebuild `game.dll`
  while the editor runs and it is reloaded in place.
- **Ship it** with `nox.ps1 package -Config release`: a folder with `nox_game.exe`,
  the engine DLLs, your `game.dll`, the scenes and the cooked assets they use.

## Architecture

```
editor.exe / nox_game.exe          host: owns the scene, loads the modules
    ├── engine.platform.dll        window, raw OS input (Win32)
    ├── engine.input.dll           actions, bindings, gamepad (XInput)
    ├── engine.renderer.dll        Direct3D 12
    ├── engine.scene.dll           entities and components (EnTT)
    ├── engine.physics.dll         Jolt Physics
    ├── engine.audio.dll           miniaudio
    ├── engine.debugdraw.dll       debug shapes and labels (optional)
    ├── engine.scripting.dll       game.dll hot reload (editor only)
    └── game.dll                   your gameplay code
```

A few rules hold everywhere:

- **Modules talk through interfaces.** No STL types or exceptions cross a DLL boundary;
  only PODs, handles and plain function pointers.
- **Stable IDs on disk, handles at runtime.** Files store UUIDs; runtime handles are
  never written anywhere, so renaming or moving an asset breaks nothing.
- **All-or-nothing loading.** A file is parsed and validated completely before any
  live state changes.
- **The engine runs without the editor.** `nox_game.exe` links no editor, ImGui or
  cooker code.

The design of every system, with the decisions and the alternatives that were
rejected: [`documentation/engine_design.md`](documentation/engine_design.md).

## Known limitations

- Windows and Direct3D 12 only.
- No project browser yet: each game has its own build of the editor.
- Models: glTF (`.gltf` / `.glb`) and OBJ. No FBX.
- No transparent (blended) materials, double-sided materials or particles yet.
- No root motion, blend spaces, animation state machines or prefabs yet.
- No audio components yet (the audio module exists, but no component uses it).
- Only one shadowed light (the sun); point lights don't cast shadows.
- Assets are never unloaded while the game runs.

What's planned next: [`documentation/roadmap.md`](documentation/roadmap.md).

## Licence

Nox is released under the [MIT licence](LICENSE), including its project-original
assets. Third-party code, fonts and assets keep their own licences: see
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for the code and fonts. Every asset's origin is listed in
[`game/assets/ASSETS.md`](game/assets/ASSETS.md).

The sample project uses CC0 assets by [Quaternius](https://quaternius.com) (the
character), [Poly Haven](https://polyhaven.com) (the sky) and the
[Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets)
(the lanterns).

---

Made by Jesse Mampaey · [jessemampaey.dev](https://jessemampaey.dev) ·
[dev blog](https://jmampaey.github.io)