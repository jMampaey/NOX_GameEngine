# 3D Game Engine — Architecture & Setup Guide

> A DLL-based, modular 3D game engine with a full editor targeting feature parity with Unreal Engine, Unity, and Godot.

---

## Table of Contents

1. [Architecture Overview](#architecture-overview)
2. [Module Breakdown](#module-breakdown)
3. [DLL Boundary Rules](#dll-boundary-rules)
4. [Project Layout](#project-layout)
5. [Build System](#build-system)
6. [IDE Setup](#ide-setup)
7. [The Interface Pattern](#the-interface-pattern)
8. [Build Order](#build-order)

---

## Architecture Overview

The engine is split into discrete DLLs, each owning a well-defined responsibility. The host executable (`Editor.exe` or `Game.exe`) loads them at runtime via `LoadLibrary` and communicates with each module only through pure abstract C++ interfaces. Concrete implementations never leak across DLL boundaries.

```
Editor.exe
    │
    ├── Engine.Core.dll       (ECS, memory, events)
    ├── Engine.Renderer.dll   (RHI, draw calls, render passes)
    ├── Engine.Scene.dll      (transforms, spatial queries)
    ├── Engine.Physics.dll    (rigidbodies, collision)
    ├── Engine.Audio.dll      (mixer, 3D spatializer)
    ├── Engine.Scripting.dll  (hot-reload host)
    │
    ├── Platform.dll          (window, input, file I/O)
    └── Game.dll              (gameplay code — hot-reloadable)
```

All pure abstract interface headers live in `/Shared/include` and are shared across every module with no DLL of their own.

---

## Module Breakdown

| Module | Binary | Responsibilities |
|---|---|---|
| **Engine.Core** | `.dll` | ECS, custom memory allocators, event bus |
| **Engine.Renderer** | `.dll` | RHI abstraction, D3D12/Vulkan backends, render passes |
| **Engine.Scene** | `.dll` | Transform hierarchy, spatial queries, scene graph |
| **Engine.Physics** | `.dll` | Wraps PhysX or Jolt Physics |
| **Engine.Audio** | `.dll` | Audio mixer, 3D spatializer |
| **Engine.Scripting** | `.dll` | Hot-reload host for `Game.dll` |
| **Platform** | `.dll` | Window creation, input, file I/O — wraps Win32/SDL2 |
| **Editor** | `.exe` | Viewport, panels, asset browser, undo/redo, scene tree |
| **Game** | `.dll` | Gameplay systems and components — hot-reloaded at runtime |
| **Engine.Interfaces** | headers only | Pure abstract interfaces shared across all modules |

---

## DLL Boundary Rules

These rules are non-negotiable for ABI stability and safe hot-reloading.

**1. Never pass STL containers across boundaries**

`std::string`, `std::vector`, and other STL types have no stable ABI across compiler versions or CRT configurations. Instead, pass raw pointers with a size, or define your own handle types in the shared headers.

```cpp
// Bad — std::string crosses the boundary
virtual void LoadAsset(const std::string& path) = 0;

// Good — raw pointer + length
virtual void LoadAsset(const char* path, uint32_t len) = 0;
```

**2. Never throw exceptions across boundaries**

Catch everything inside the DLL and return error codes or a result type. C++ exceptions are not guaranteed to propagate safely across DLL boundaries, especially with mixed compiler settings.

```cpp
// Bad
virtual Mesh* Load(const char* path) = 0;  // might throw internally

// Good
virtual bool Load(const char* path, Mesh** outMesh, ErrorCode* outError) = 0;
```

**3. One factory function per DLL**

Every DLL exports exactly one creation and one destruction function via `extern "C"` to avoid C++ name mangling.

```cpp
extern "C" __declspec(dllexport) IRenderer* CreateRenderer();
extern "C" __declspec(dllexport) void       DestroyRenderer(IRenderer*);
```

---

## Project Layout

```
/
├── Shared/
│   └── include/          # Pure abstract headers — no DLL
│       ├── IModule.h
│       ├── IRenderer.h
│       ├── IScene.h
│       └── ...
│
├── Engine/
│   ├── Core/
│   │   ├── CMakeLists.txt
│   │   └── src/
│   ├── Renderer/
│   ├── Scene/
│   ├── Physics/
│   ├── Audio/
│   └── Scripting/
│
├── Platform/
│   ├── CMakeLists.txt
│   └── src/
│
├── Editor/
│   ├── CMakeLists.txt
│   └── src/
│
├── Game/
│   ├── CMakeLists.txt
│   └── src/
│
├── CMakeLists.txt        # Root
└── CMakePresets.json
```

---

## Build System

**Use CMake 3.25+ with CMakePresets.json.** A Visual Studio `.sln` becomes unmanageable with 8+ interdependent DLL targets. CMake handles the `.lib`/`.dll` split on MSVC automatically, models interface layering cleanly through `target_link_libraries`, and keeps the project portable.

### Root CMakeLists.txt

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyEngine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# All DLLs and EXEs go to the same bin/ folder so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# Shared interface headers — no DLL, just includes
add_library(Engine.Interfaces INTERFACE)
target_include_directories(Engine.Interfaces INTERFACE
    "${CMAKE_SOURCE_DIR}/Shared/include"
)

add_subdirectory(Engine/Platform)
add_subdirectory(Engine/Core)
add_subdirectory(Engine/Renderer)
add_subdirectory(Engine/Scene)
add_subdirectory(Engine/Physics)
add_subdirectory(Engine/Audio)
add_subdirectory(Engine/Scripting)
add_subdirectory(Editor)
add_subdirectory(Game)
```

### Per-module CMakeLists.txt (example: Engine.Core)

```cmake
add_library(Engine.Core SHARED)

target_sources(Engine.Core PRIVATE
    src/Memory/Allocator.cpp
    src/ECS/Registry.cpp
    src/Events/EventBus.cpp
    src/CoreModule.cpp
)

target_include_directories(Engine.Core PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(Engine.Core
    PUBLIC  Engine.Interfaces
    PRIVATE Engine.Platform
)

target_compile_definitions(Engine.Core PRIVATE ENGINE_CORE_EXPORTS)
```

### CMakePresets.json

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "base",
      "hidden": true,
      "generator": "Ninja Multi-Config",
      "binaryDir": "${sourceDir}/build/${presetName}",
      "cacheVariables": {
        "CMAKE_EXPORT_COMPILE_COMMANDS": "ON"
      }
    },
    {
      "name": "windows-msvc",
      "displayName": "Windows (MSVC)",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_C_COMPILER":   "cl",
        "CMAKE_CXX_COMPILER": "cl"
      }
    },
    {
      "name": "windows-clang",
      "displayName": "Windows (clang-cl)",
      "inherits": "base",
      "cacheVariables": {
        "CMAKE_C_COMPILER":   "clang-cl",
        "CMAKE_CXX_COMPILER": "clang-cl"
      }
    }
  ],
  "buildPresets": [
    { "name": "debug",   "configurePreset": "windows-msvc", "configuration": "Debug"   },
    { "name": "release", "configurePreset": "windows-msvc", "configuration": "Release" }
  ]
}
```

### Common build commands

```bash
# Configure (first time only)
cmake --preset windows-msvc

# Build everything in Debug
cmake --build --preset debug

# Build a single module
cmake --build --preset debug --target Engine.Core

# Build Release
cmake --build --preset release
```

> `CMAKE_RUNTIME_OUTPUT_DIRECTORY` pointing all targets to the same `bin/` folder is critical. Windows searches the EXE's directory first when resolving `LoadLibrary`, so all DLLs must live next to the host executable.

---

## IDE Setup

### Recommended: CLion (JetBrains)

CLion is the JetBrains C/C++ IDE — the workflow is immediately familiar coming from Rider, with the same shortcuts, refactoring tools, and debugger UI.

**Why it fits this project:**
- CMake is its native project format — reads `CMakeLists.txt` and `CMakePresets.json` directly
- Understands `target_include_directories` and `target_link_libraries`, so cross-module navigation just works
- The CMake tool window lists all your DLL targets and builds them individually
- Run/Debug configurations map directly to your CMake build presets
- Built-in memory profiler integration — useful when writing custom allocators

**Cost:** CLion requires a JetBrains subscription, but it's free for students via the [JetBrains Education Programme](https://www.jetbrains.com/community/education/). As a game programming student you almost certainly qualify — it covers the entire JetBrains suite including Rider.

### Alternative: VS Code + clangd

Free, lightweight, and works well for CMake projects. The `CMAKE_EXPORT_COMPILE_COMMANDS ON` preset generates a `compile_commands.json` that the `clangd` extension reads for accurate include resolution and cross-module navigation. More setup effort than CLion, but costs nothing.

### What to avoid

Visual Studio treats CMake as a second-class citizen — it wraps it in its own layer and the experience is noticeably rougher than CLion. Since the project is moving away from `.sln` files, there's no strong reason to use VS as the primary editor.

---

## The Interface Pattern

Every DLL follows the same pattern. The interface lives in `/Shared/include`, the concrete implementation stays inside the DLL, and the host only ever holds a pointer to the interface.

```cpp
// Shared/include/IRenderer.h
struct IRenderer {
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;
    virtual void BeginFrame() = 0;
    virtual void EndFrame()   = 0;
    virtual void Shutdown()   = 0;
    virtual ~IRenderer() = default;
};

// Renderer/src/RendererModule.cpp
#include "D3D12Renderer.h"

extern "C" __declspec(dllexport) IRenderer* CreateRenderer() {
    return new D3D12Renderer();
}
extern "C" __declspec(dllexport) void DestroyRenderer(IRenderer* r) {
    delete r;
}

// Editor/src/main.cpp  — host side
HMODULE lib = LoadLibrary("Engine.Renderer.dll");
auto create  = (IRenderer*(*)())GetProcAddress(lib, "CreateRenderer");
auto destroy = (void(*)(IRenderer*))GetProcAddress(lib, "DestroyRenderer");

IRenderer* renderer = create();
renderer->Init(hwnd, 1920, 1080);
```

---

## Build Order & Implementation Plan

Build the modules in this order to keep dependencies manageable and get something on screen as early as possible. Each phase builds on the previous one — don't move to the next phase until the current one compiles cleanly and the milestone is met.

---

### Phase 0 — Project Scaffold
**Goal:** Empty but correctly structured CMake project that configures and builds without errors.

- [x] Create the folder structure from the [Project Layout](#project-layout) section
- [x] Write the root `CMakeLists.txt` with all `add_subdirectory` calls
- [x] Write a stub `CMakeLists.txt` in every module folder (empty `add_library` / `add_executable` targets are fine for now)
- [x] Write `CMakePresets.json` with `windows-msvc` and `windows-clang` presets
- [x] Run `cmake --preset windows-msvc` and confirm it configures without errors
- [x] Run `cmake --build --preset debug` and confirm it builds (even though nothing does anything yet)
- [x] Open the project in CLion and confirm all targets appear in the CMake tool window

**Milestone:** `cmake --build --preset debug` succeeds with zero errors. All stub DLLs exist in `bin/`.

---

### Phase 1 — Shared Interfaces
**Goal:** Define the contracts every module will implement before writing any implementation code.

- [x] Create `Shared/include/IModule.h` — base interface every DLL implements
  ```cpp
  struct IModule {
      virtual bool Init()     = 0;
      virtual void Shutdown() = 0;
      virtual ~IModule()      = default;
  };
  ```
- [x] Create `Shared/include/IPlatform.h` — window and input interface
- [x] Create `Shared/include/IRenderer.h` — begin/end frame, swap chain
- [x] Create `Shared/include/IScene.h` — entity creation, transform queries
- [x] Create `Shared/include/Types.h` — shared POD types (`Vec3`, `Mat4`, `Handle<T>`, `ErrorCode`) that are safe to pass across DLL boundaries
- [x] Confirm `Engine.Interfaces` INTERFACE target exposes all of the above to every module via `target_link_libraries`

**Rules to follow while writing interfaces:**
- No STL types in any method signature — use raw pointers, `const char*`, and `uint32_t` sizes
- No concrete types — only forward declarations and POD structs
- Every method that can fail returns `bool` or `ErrorCode`, never throws

**Milestone:** All interface headers compile in isolation. Every module's stub `CMakeLists.txt` links against `Engine.Interfaces` and builds cleanly.

---

### Phase 2 — Platform.dll
**Goal:** Open a native Win32 window and poll keyboard/mouse input. No rendering yet.

- [ ] Implement `IPlatform` in `Platform/src/Win32Platform.cpp`
    - [ ] `CreateWindow()` using `RegisterClassEx` + `CreateWindowEx`
    - [ ] `PollEvents()` — message pump (`PeekMessage` / `TranslateMessage` / `DispatchMessage`)
    - [ ] `IsKeyDown(KeyCode)` — basic keyboard state via `GetAsyncKeyState` or a WM_KEYDOWN table
    - [ ] `GetMousePosition()`, `IsMouseButtonDown()`
    - [ ] `ShouldClose()` — returns true after `WM_DESTROY`
- [ ] Export `CreatePlatform()` / `DestroyPlatform()` via `extern "C"`
- [ ] Write a minimal test executable (`Sandbox/main.cpp`) that loads `Platform.dll`, opens a window, and runs a message loop until the window is closed
- [ ] Confirm `Platform.dll` appears in `bin/` and the test exe loads it with `LoadLibrary`

**Milestone:** A resizable native window opens, stays open, and closes cleanly when the X button is clicked. No crashes on exit.

---

### Phase 3 — Engine.Core.dll
**Goal:** A working ECS and a linear memory allocator. No rendering, no platform dependency.

**Memory allocator first:**
- [ ] Implement a linear (arena) allocator in `Core/src/Memory/LinearAllocator.cpp`
    - Allocate a large block upfront with `VirtualAlloc`
    - Bump a pointer for each allocation
    - Reset the whole arena in one call (no per-object free)
- [ ] Implement a pool allocator for fixed-size objects (used later for ECS components)

**ECS second:**
- [ ] Define `EntityId` as a `uint32_t` typedef in `Shared/include/Types.h`
- [ ] Implement `Registry` in `Core/src/ECS/Registry.cpp`
    - [ ] `CreateEntity()` → returns `EntityId`
    - [ ] `DestroyEntity(EntityId)`
    - [ ] `AddComponent<T>(EntityId, T)` — stored in a typed component array
    - [ ] `GetComponent<T>(EntityId)` → returns `T*` or `nullptr`
    - [ ] `View<T...>()` — iterates entities that have all of T...
- [ ] Implement a basic `EventBus` — synchronous publish/subscribe, no heap allocation per dispatch

**Milestone:** A unit-test executable creates 1000 entities, attaches components, iterates them with `View<>`, and destroys them without any memory leaks (verify with the Visual Studio diagnostic tools or AddressSanitizer).

---

### Phase 4 — Engine.Renderer.dll
**Goal:** Clear the screen to a solid colour through an `IRenderer` interface. No geometry yet.

- [ ] Choose your graphics API — **D3D12** (Windows-only, more complex, industry standard) or **Vulkan** (cross-platform, even more verbose). D3D12 is recommended to start.
- [ ] Implement `IRenderer` in `Renderer/src/D3D12Renderer.cpp`
    - [ ] `Init(void* hwnd, uint32_t w, uint32_t h)` — create device, command queue, swap chain, RTV heap, command allocator
    - [ ] `BeginFrame()` — reset command allocator, transition back buffer to `RENDER_TARGET`
    - [ ] `Clear(float r, float g, float b)` — record a `ClearRenderTargetView` command
    - [ ] `EndFrame()` — transition to `PRESENT`, execute command list, `Present(1, 0)`
    - [ ] `Resize(uint32_t w, uint32_t h)` — recreate swap chain buffers
    - [ ] `Shutdown()` — flush the GPU, release all COM objects in reverse creation order
- [ ] Export `CreateRenderer()` / `DestroyRenderer()` via `extern "C"`
- [ ] Extend the `Sandbox` test executable to also load `Engine.Renderer.dll` and call `BeginFrame` / `Clear` / `EndFrame` each loop iteration

**Milestone:** A window with a solid-colour background (e.g. dark grey) that redraws every frame at a stable frame rate. No validation errors from the D3D12 debug layer.

---

### Phase 5 — Editor.exe (shell)
**Goal:** An ImGui window docked inside the native window, with a menu bar and an empty viewport panel. No scene content yet.

- [ ] Add [Dear ImGui](https://github.com/ocornut/imgui) as a subdirectory or via CMake `FetchContent`
- [ ] Implement the ImGui D3D12 backend — `ImGui_ImplWin32_Init` + `ImGui_ImplDX12_Init`
- [ ] Create an `EditorUI` class in `Editor/src/`
    - [ ] `BeginFrame()` — calls `ImGui_ImplDX12_NewFrame`, `ImGui_ImplWin32_NewFrame`, `ImGui::NewFrame`
    - [ ] `EndFrame()` — calls `ImGui::Render`, records ImGui draw data into the command list
    - [ ] `DrawMainMenuBar()` — File, Edit, Window menus (stubs for now)
    - [ ] `DrawViewport()` — an `ImGui::Image` panel where the 3D scene will eventually render
    - [ ] `DrawSceneTree()` — empty panel, placeholder for the entity list
    - [ ] `DrawInspector()` — empty panel, placeholder for component properties
- [ ] Wire `EditorUI` into the main loop between `BeginFrame` and `EndFrame`

**Milestone:** The editor opens with a docked ImGui layout — menu bar at the top, viewport in the centre, scene tree on the left, inspector on the right. All panels are empty but stable. No crashes after 60 seconds of idle.

---

### Phase 6 — Engine.Scene.dll
**Goal:** Load a transform hierarchy and display entity names in the editor's scene tree panel.

- [ ] Implement `IScene` in `Scene/src/SceneManager.cpp`
    - [ ] `CreateEntity(const char* name)` → `EntityId` — delegates to `Engine.Core`'s `Registry`
    - [ ] `DestroyEntity(EntityId)`
    - [ ] `SetParent(EntityId child, EntityId parent)` — stores the hierarchy
    - [ ] `GetWorldTransform(EntityId)` → `Mat4` — walks up the parent chain and multiplies local transforms
    - [ ] `GetChildren(EntityId, EntityId* outBuf, uint32_t* outCount)` — fills a caller-provided buffer (no `std::vector` across the boundary)
- [ ] Add a `TransformComponent` to every entity via `Engine.Core`'s ECS — position, rotation, scale
- [ ] Update `Editor`'s `DrawSceneTree()` to call `IScene::GetChildren` recursively and render the hierarchy with `ImGui::TreeNode`
- [ ] Update `DrawInspector()` to show the selected entity's `TransformComponent` fields as draggable `ImGui::DragFloat3` widgets

**Milestone:** You can create entities in code, see them in the scene tree, select one, and edit its transform in the inspector. Transform changes are reflected immediately.

---

### Phase 7 — Game.dll & Hot Reload
**Goal:** Gameplay code lives in a separate DLL that can be recompiled and reloaded while the editor is running.

- [ ] Define a `IGameModule` interface in `Shared/include/IGameModule.h`
  ```cpp
  struct IGameModule : IModule {
      virtual void OnUpdate(float deltaTime) = 0;
  };
  ```
- [ ] Implement `Engine.Scripting.dll`
    - [ ] `LoadGame(const char* dllPath)` — calls `LoadLibrary`, resolves `CreateGameModule`
    - [ ] `UnloadGame()` — calls `DestroyGameModule`, then `FreeLibrary`
    - [ ] `ReloadGame()` — copies the freshly compiled `Game.dll` to a timestamped temp path, unloads the old one, loads the new one (copying avoids file-lock issues)
    - [ ] File watcher thread — polls `Game.dll`'s last-write time every 500 ms, triggers `ReloadGame()` when it changes
- [ ] Implement `Game.dll` with a stub `IGameModule` that prints "OnUpdate" to the editor console
- [ ] Add a `cmake --build --target Game` hotkey or script so you can recompile `Game.dll` with one keypress
- [ ] Add a console panel to the editor (`DrawConsole()`) so you can see `OnUpdate` output without attaching a debugger

**Milestone:** With the editor running, you recompile `Game.dll` from the terminal. Within one second the editor reloads it automatically and the console shows output from the new code — without restarting the editor.

---

### Phase 8 — Engine.Physics.dll & Engine.Audio.dll
These can be implemented in either order once Phase 7 is stable.

**Physics:**
- [ ] Integrate [Jolt Physics](https://github.com/jrouwe/JoltPhysics) (recommended — MIT licence, modern, well documented) or PhysX as a static lib inside `Engine.Physics.dll`
- [ ] Expose `IPhysics` — `CreateRigidbody`, `SetVelocity`, `Step(float dt)`, `GetTransform(bodyId)`
- [ ] Wire `IPhysics::Step` into the main loop update before rendering

**Audio:**
- [ ] Integrate [miniaudio](https://miniaud.io/) (single-header, MIT) inside `Engine.Audio.dll`
- [ ] Expose `IAudio` — `LoadSound(const char* path)`, `PlaySound(SoundId)`, `SetListenerTransform(Mat4)`