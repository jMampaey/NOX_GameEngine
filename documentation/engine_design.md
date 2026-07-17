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
8. [Testing](#testing)
9. [Completed Phases](#completed-phases)
10. [Fixes & Next Steps](#fixes--next-steps)
11. [Phase 10 — Asset Pipeline & Multiple Meshes](#phase-10--asset-pipeline--multiple-meshes)
12. [Phase 11 — Textures & Materials](#phase-11--textures--materials)
13. [Phase 12 — Material Registry & Per-Entity Assignment](#phase-12--material-registry--per-entity-assignment)
14. [Asset Pipeline Architecture](#asset-pipeline-architecture)

---

## Architecture Overview

The engine is split into discrete DLLs, each owning a well-defined responsibility. The host executable (`Editor.exe` or `Game.exe`) loads them at runtime via `LoadLibrary` and communicates with each module only through pure abstract C++ interfaces. Concrete implementations never leak across DLL boundaries.

```
Editor.exe
    │
    ├── engine.renderer.dll   (RHI, draw calls, render passes)
    ├── engine.scene.dll      (transforms, spatial queries)
    ├── engine.physics.dll    (rigidbodies, collision)
    ├── engine.audio.dll      (mixer, 3D spatializer)
    ├── engine.scripting.dll  (hot-reload host)
    │
    ├── engine.platform.dll   (window, input, file I/O)
    └── game.dll              (gameplay code — hot-reloadable)
```

> **Note:** `engine.core` (ECS, allocators, event bus) is intentionally **not** a DLL. Its primitives are low-level enough that a DLL boundary adds overhead with no benefit — `engine.core.objects` is always linked as an OBJECT library directly into targets that need it.

All pure abstract interface headers live in `/shared/include` and are shared across every module with no DLL of their own.

---

## Module Breakdown

| Module | Binary | Responsibilities |
|---|---|---|
| **engine.core** | OBJECT library | ECS, custom memory allocators, event bus — always linked statically, never a DLL |
| **engine.renderer** | `.dll` | RHI abstraction, D3D12 backend, render passes |
| **engine.scene** | `.dll` | Transform hierarchy, spatial queries, scene graph |
| **engine.physics** | `.dll` | Wraps Jolt Physics |
| **engine.audio** | `.dll` | Audio mixer, 3D spatializer — wraps miniaudio |
| **engine.scripting** | `.dll` | Hot-reload host for `game.dll` |
| **engine.platform** | `.dll` | Window creation, input, file I/O — wraps Win32 |
| **editor** | `.exe` | Viewport, panels, scene tree, inspector |
| **game** | `.dll` | Gameplay systems and components — hot-reloaded at runtime |
| **engine.interfaces** | headers only | Pure abstract interfaces shared across all modules |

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
├── shared/
│   └── include/                # Pure abstract headers — no DLL
│       ├── i_module.hpp
│       ├── i_platform.hpp
│       ├── i_renderer.hpp
│       ├── i_scene.hpp
│       ├── i_physics.hpp
│       ├── i_audio.hpp
│       ├── i_game_module.hpp
│       ├── i_scripting.hpp
│       ├── game_context.hpp    # POD of interface pointers passed to IGameModule::Init
│       ├── module_loader.hpp   # ScopedModule<T> RAII DLL loader
│       ├── math.hpp
│       └── types.hpp           # EntityId, Vec3, Mat4, Vertex, MeshHandle, …
│
├── engine/
│   ├── core/
│   │   ├── CMakeLists.txt
│   │   └── src/
│   │       ├── ecs/
│   │       ├── events/
│   │       └── memory/
│   ├── renderer/
│   ├── scene/
│   ├── physics/
│   ├── audio/
│   ├── scripting/
│   └── platform/
│       └── src/
│           └── win32_platform.cpp
│
├── editor/
│   ├── CMakeLists.txt
│   └── src/
│       ├── editor_app.cpp/.hpp     # Owns module lifetime, main loop
│       ├── editor_camera.cpp/.hpp  # Free-fly WASD+mouse camera
│       ├── editor_ui.cpp/.hpp      # Dockspace + panel draw loop
│       └── panels/
│           ├── i_panel.hpp
│           ├── scene_tree_panel.cpp/.hpp
│           ├── inspector_panel.cpp/.hpp
│           ├── viewport_panel.cpp/.hpp
│           └── performance_panel.cpp/.hpp
│
├── game/
│   ├── CMakeLists.txt
│   └── src/
│
├── sandbox/
│   ├── CMakeLists.txt
│   └── src/
│       └── main.cpp
│
├── tests/
│   ├── CMakeLists.txt
│   ├── main.cpp
│   ├── test_linear_allocator.cpp
│   ├── test_pool_allocator.cpp
│   ├── test_registry.cpp
│   ├── test_event_bus.cpp
│   ├── test_renderer.cpp
│   ├── test_math.cpp
│   ├── test_scene.cpp
│   ├── test_scripting.cpp
│   ├── test_physics.cpp
│   ├── test_audio.cpp
│   ├── test_physics_baseline.cpp   # physics regression golden values
│   └── test_soak.cpp               # DLL lifetime soak tests (engine.soak target)
│
├── vcpkg.json                # vcpkg manifest — declares all dependencies
├── vcpkg-configuration.json  # pins registry baseline for reproducible builds
├── CMakeLists.txt            # Root
└── CMakePresets.json
```

---

## Build System

**Use CMake 3.25+ with CMakePresets.json.** A Visual Studio `.sln` becomes unmanageable with 8+ interdependent DLL targets. CMake handles the `.lib`/`.dll` split on MSVC automatically, models interface layering cleanly through `target_link_libraries`, and keeps the project portable.

### Dependency Management — vcpkg

All external dependencies are managed via **vcpkg** in manifest mode. Dependencies are declared in `vcpkg.json` and pinned via `vcpkg-configuration.json`. On first configure, CMake automatically runs `vcpkg install` and makes all packages available via `find_package`.

**Prerequisites:**
- vcpkg installed at `C:\vcpkg` (clone from https://github.com/microsoft/vcpkg and run `bootstrap-vcpkg.bat`)
- `C:\vcpkg` on your system PATH
- The vcpkg toolchain file referenced in `CMakePresets.json`

**Current dependencies (`vcpkg.json`):**

| Package | Version | Used by |
|---|---|---|
| `entt` | ≥ 3.13.2 | engine.core (ECS) |
| `doctest` | ≥ 2.4.11 | tests |
| `imgui` | ≥ 1.91.0 | editor (docking, DX12, Win32 backends) |
| `joltphysics` | ≥ 5.1.0 | engine.physics |
| `miniaudio` | ≥ 0.11.21 | engine.audio |

To add a new dependency, add it to `vcpkg.json` and run `cmake --preset debug` — vcpkg installs it automatically.

### Root CMakeLists.txt

```cmake
cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# All DLLs and EXEs go to the same bin/ folder so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# Shared interface headers — no DLL, just includes
add_library(engine.interfaces INTERFACE
        shared/include/math.hpp
        shared/include/i_game_module.hpp
        shared/include/i_scripting.hpp
        shared/include/i_physics.hpp
        shared/include/i_audio.hpp)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/shared/include"
)

# Third party — all managed via vcpkg
find_package(EnTT   CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(imgui  CONFIG REQUIRED)

enable_testing()
set(CTEST_TEST_TIMEOUT 120)

# /W4 /WX on all targets — /external:W0 suppresses warnings from vcpkg headers
add_compile_options(/W4 /WX /external:anglebrackets /external:W0)

add_subdirectory(engine/platform)
add_subdirectory(engine/core)
add_subdirectory(engine/renderer)
add_subdirectory(engine/scene)
add_subdirectory(engine/physics)
add_subdirectory(engine/audio)
add_subdirectory(engine/scripting)
add_subdirectory(editor)
add_subdirectory(sandbox)
add_subdirectory(tests)
add_subdirectory(game)
```

### Per-module CMakeLists.txt (example: engine.core)

`engine.core` is an OBJECT library — it has no DLL of its own. Other modules and tests link against `engine.core.objects` directly.

```cmake
add_library(engine.core.objects OBJECT)

target_sources(engine.core.objects PRIVATE
        src/memory/linear_allocator.cpp
        src/memory/pool_allocator.cpp
        src/ecs/registry.cpp
        src/events/event_bus.cpp
)

target_include_directories(engine.core.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.core.objects
        PUBLIC engine.interfaces
        PUBLIC EnTT::EnTT
)
```

### CMakePresets.json

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "debug",
      "displayName": "Debug",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/Debug",
      "cacheVariables": {
        "CMAKE_CXX_COMPILER":            "cl",
        "CMAKE_BUILD_TYPE":              "Debug",
        "CMAKE_EXPORT_COMPILE_COMMANDS": "ON",
        "CMAKE_POLICY_VERSION_MINIMUM":  "3.5",
        "CMAKE_TOOLCHAIN_FILE":          "C:/vcpkg/scripts/buildsystems/vcpkg.cmake"
      }
    },
    {
      "name": "release",
      "displayName": "Release",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/Release",
      "cacheVariables": {
        "CMAKE_CXX_COMPILER":            "cl",
        "CMAKE_BUILD_TYPE":              "Release",
        "CMAKE_EXPORT_COMPILE_COMMANDS": "ON",
        "CMAKE_POLICY_VERSION_MINIMUM":  "3.5",
        "CMAKE_TOOLCHAIN_FILE":          "C:/vcpkg/scripts/buildsystems/vcpkg.cmake"
      }
    }
  ],
  "buildPresets": [
    { "name": "debug",   "displayName": "Debug",   "configurePreset": "debug"   },
    { "name": "release", "displayName": "Release",  "configurePreset": "release" }
  ]
}
```

### Common build commands

```bash
# Configure (first time — also runs vcpkg install automatically)
cmake --preset debug

# Build everything
cmake --build --preset debug

# Build a single module
cmake --build --preset debug --target engine.core

# Run tests
cmake --build --preset debug --target engine.tests
./build/Debug/bin/engine.tests.exe --duration=true
```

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
- Native vcpkg integration — detects the toolchain file from `CMakePresets.json` automatically

**Cost:** CLion requires a JetBrains subscription, but it's free for students via the [JetBrains Education Programme](https://www.jetbrains.com/community/education/).

### Naming conventions

- **Folders and files:** lowercase with underscores (`win32_platform.cpp`, `i_platform.hpp`)
- **Classes and methods:** PascalCase (`IPlatform`, `OpenWindow`)
- **CMake targets:** lowercase with dots (`engine.core`, `engine.platform`)

---

## The Interface Pattern

Every DLL follows the same pattern. The interface lives in `/shared/include`, the concrete implementation stays inside the DLL, and the host only ever holds a pointer to the interface.

```cpp
// shared/include/i_renderer.hpp
struct IRenderer {
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;
    virtual void BeginFrame() = 0;
    virtual void EndFrame()   = 0;
    virtual void Shutdown()   = 0;
    virtual ~IRenderer() = default;
};

// engine/renderer/src/d3d12_renderer.cpp
extern "C" __declspec(dllexport) IRenderer* CreateRenderer() {
    return new D3D12Renderer();
}
extern "C" __declspec(dllexport) void DestroyRenderer(IRenderer* r) {
    delete r;
}

// sandbox/src/main.cpp — host side
HMODULE lib = LoadLibraryA("engine.renderer.dll");
auto create  = (IRenderer*(*)())GetProcAddress(lib, "CreateRenderer");
auto destroy = (void(*)(IRenderer*))GetProcAddress(lib, "DestroyRenderer");

IRenderer* renderer = create();
renderer->Init(hwnd, 1920, 1080);
```

---

## Testing

Unit tests live in `tests/` and use **doctest** (installed via vcpkg). Tests link directly against `engine.core.objects` and `engine.scene.objects` (OBJECT libraries) rather than their DLLs, so they can access internal headers without going through the exported C functions. Tests that exercise DLL boundaries (renderer, scripting, physics, audio) load DLLs at runtime via `LoadLibraryA`, mirroring the runtime pattern.

**Rule: every new system gets a test file before moving to the next phase.**

There are three test executables:

| Target | Purpose | How to run |
|---|---|---|
| `engine.tests` | Fast unit tests — run on every build via the CLion test panel | Test panel or terminal |
| `engine.soak` | DLL lifetime soak tests — too slow for the test panel, run manually | CMake Application run config |
| `engine.asan` | Allocator tests compiled with `/fsanitize=address` | CMake Application run config |

```cmake
# tests/CMakeLists.txt (abbreviated)
add_executable(engine.tests)
target_sources(engine.tests PRIVATE
        main.cpp
        test_linear_allocator.cpp
        test_pool_allocator.cpp
        test_registry.cpp
        test_event_bus.cpp
        test_renderer.cpp
        test_math.cpp
        test_scene.cpp
        test_scripting.cpp
        test_physics.cpp
        test_audio.cpp
        test_physics_baseline.cpp
)
target_link_libraries(engine.tests PRIVATE
        engine.core.objects engine.scene.objects doctest::doctest psapi)

add_executable(engine.soak)
target_sources(engine.soak PRIVATE main.cpp test_soak.cpp test_integrated_soak.cpp test_hotreload_race.cpp)
target_link_libraries(engine.soak PRIVATE
        engine.core.objects engine.scene.objects doctest::doctest psapi)

# ASan variant — core objects recompiled with /fsanitize=address
add_library(engine.core.objects.asan OBJECT)
target_sources(engine.core.objects.asan PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory/linear_allocator.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory/pool_allocator.cpp"
)
target_compile_options(engine.core.objects.asan PRIVATE /fsanitize=address /Zi)

add_executable(engine.asan)
target_sources(engine.asan PRIVATE main.cpp test_linear_allocator.cpp test_pool_allocator.cpp)
target_link_libraries(engine.asan PRIVATE engine.core.objects.asan doctest::doctest)
target_compile_options(engine.asan PRIVATE /fsanitize=address /Zi)

include(doctest)
doctest_discover_tests(engine.tests)
doctest_discover_tests(engine.soak)
```

Run unit tests from CLion by selecting the `engine.tests` target, or from the terminal:

```bash
cmake --build --preset debug --target engine.tests
./build/Debug/bin/engine.tests.exe --duration=true
```

Run soak and ASan tests via their dedicated CMake Application run configurations in CLion (working directory must be `build/Debug/bin` so `LoadLibraryA` finds the DLLs).

---

## Completed Phases

Phases 0–9 are complete. All milestones met and verified by the test suite.

---

### Phase 0 — Project Scaffold
**Goal:** Empty but correctly structured CMake project that configures and builds without errors.

- [x] Create the folder structure from the [Project Layout](#project-layout) section
- [x] Write the root `CMakeLists.txt` with all `add_subdirectory` calls
- [x] Write a stub `CMakeLists.txt` in every module folder (empty `add_library` / `add_executable` targets are fine for now)
- [x] Write `CMakePresets.json` with Debug and Release presets
- [x] Run `cmake --preset debug` and confirm it configures without errors
- [x] Run `cmake --build --preset debug` and confirm it builds (even though nothing does anything yet)
- [x] Open the project in CLion and confirm all targets appear in the CMake tool window

**Milestone:** `cmake --build --preset debug` succeeds with zero errors. All stub DLLs exist in `bin/`.

---

### Phase 1 — Shared Interfaces
**Goal:** Define the contracts every module will implement before writing any implementation code.

- [x] Create `shared/include/i_module.hpp` — base interface every DLL implements
- [x] Create `shared/include/i_platform.hpp` — window and input interface
- [x] Create `shared/include/i_renderer.hpp` — begin/end frame, swap chain
- [x] Create `shared/include/i_scene.hpp` — entity creation, transform queries
- [x] Create `shared/include/types.hpp` — shared POD types (`Vec3`, `Mat4`, `EntityId`, `ErrorCode`) that are safe to pass across DLL boundaries
- [x] Confirm `engine.interfaces` INTERFACE target exposes all of the above to every module via `target_link_libraries`

**Milestone:** All interface headers compile in isolation. Every module's stub `CMakeLists.txt` links against `engine.interfaces` and builds cleanly.

---

### Phase 2 — engine.platform.dll
**Goal:** Open a native Win32 window and poll keyboard/mouse input. No rendering yet.

- [x] Implement `IPlatform` in `engine/platform/src/win32_platform.cpp`
  - [x] `OpenWindow()` using `RegisterClassEx` + `CreateWindowEx`
  - [x] `PollEvents()` — message pump (`PeekMessage` / `TranslateMessage` / `DispatchMessage`)
  - [x] `IsKeyDown(KeyCode)` — basic keyboard state via `GetAsyncKeyState`
  - [x] `GetMousePosition()`, `IsMouseButtonDown()`
  - [x] `ShouldClose()` — returns true after `WM_CLOSE`
- [x] Export `CreatePlatform()` / `DestroyPlatform()` via `extern "C"`
- [x] Write a minimal test executable (`sandbox/src/main.cpp`) that loads `engine.platform.dll`, opens a window, and runs a message loop until the window is closed
- [x] Confirm `engine.platform.dll` appears in `bin/` and the test exe loads it with `LoadLibrary`

**Milestone:** A resizable native window opens, stays open, and closes cleanly when the X button is clicked or Escape is pressed. No crashes on exit.

---

### Phase 3 — engine.core.dll
**Goal:** A working ECS, memory allocators, and event bus. No rendering, no platform dependency.

**Memory allocators:**
- [x] Implement a linear (arena) allocator in `engine/core/src/memory/linear_allocator.cpp`
  - Allocate a large block upfront with `VirtualAlloc`
  - Bump a pointer for each allocation
  - Reset the whole arena in one call (no per-object free)
- [x] Implement a pool allocator for fixed-size objects in `engine/core/src/memory/pool_allocator.cpp`
  - Fixed block size with a free list stored inside the pool's own memory
  - O(1) allocate and free

**ECS:**
- [x] Define `EntityId` as a `uint32_t` typedef in `shared/include/types.hpp`
- [x] Integrate EnTT via vcpkg
- [x] Implement `Registry` wrapper in `engine/core/src/ecs/registry.cpp`
  - [x] `CreateEntity()` → returns `EntityId`
  - [x] `DestroyEntity(EntityId)`
  - [x] `AddComponent<T>(EntityId, T)`
  - [x] `GetComponent<T>(EntityId)` → returns `T*` or `nullptr`
  - [x] `View<T...>()` — iterates entities that have all of T...

**Events:**
- [x] Implement `EventBus` in `engine/core/src/events/event_bus.cpp`
  - Synchronous publish/subscribe
  - No heap allocation per dispatch
  - Fixed-size subscriber array per event type

**Tests:**
- [x] `tests/test_linear_allocator.cpp` — alignment, reset, 1000 sequential allocations
- [x] `tests/test_pool_allocator.cpp` — free list reuse, 1000 alloc/free cycles
- [x] `tests/test_registry.cpp` — entity lifecycle, components, view iteration
- [x] `tests/test_event_bus.cpp` — subscribe, publish, unsubscribe, crossfire isolation

**Milestone:** All 26 unit tests pass. Allocators, ECS, and event bus verified correct. ✅

---

### Phase 4 — engine.renderer.dll
**Goal:** Clear the screen to a solid colour through an `IRenderer` interface. No geometry yet.

- [x] Choose your graphics API — **D3D12**
- [x] Implement `IRenderer` in `engine/renderer/src/d3d12_renderer.cpp`
  - [x] `Init(void* hwnd, uint32_t w, uint32_t h)` — create device, command queue, swap chain, RTV heap, command allocator
  - [x] `BeginFrame()` — reset command allocator, transition back buffer to `RENDER_TARGET`
  - [x] `Clear(float r, float g, float b)` — record a `ClearRenderTargetView` command
  - [x] `EndFrame()` — transition to `PRESENT`, execute command list, `Present(1, 0)`
  - [x] `Resize(uint32_t w, uint32_t h)` — recreate swap chain buffers
  - [x] `Shutdown()` — flush the GPU, release all COM objects
- [x] Export `CreateRenderer()` / `DestroyRenderer()` via `extern "C"`
- [x] Extend the sandbox to load `engine.renderer.dll` and call `BeginFrame` / `Clear` / `EndFrame` each loop iteration

**Milestone:** A window with a solid-colour background rendering at a stable frame rate through D3D12. 37 tests passing. ✅

---

### Phase 5 — editor.exe (shell)
**Goal:** An ImGui window docked inside the native window, with a menu bar and an empty viewport panel. No scene content yet.

- [x] Add Dear ImGui via vcpkg (docking-experimental, dx12-binding, win32-binding features)
- [x] Implement the ImGui D3D12 backend — `ImGui_ImplWin32_Init` + `ImGui_ImplDX12_Init`
- [x] Create `EditorUI` class in `editor/src/`
  - [x] `BeginFrame()` — calls `ImGui_ImplDX12_NewFrame`, `ImGui_ImplWin32_NewFrame`, `ImGui::NewFrame`
  - [x] `EndFrame()` — calls `ImGui::Render`, records ImGui draw data into the command list
  - [x] `DrawMainMenuBar()` — File, Edit, Window menus
  - [x] `DrawViewport()` — centre panel
  - [x] `DrawSceneTree()` — left panel
  - [x] `DrawInspector()` — right panel
- [x] Wire `EditorUI` into the main loop with its own D3D12 command list injected via `SubmitCommandList`
- [x] Docked layout with `DockBuilder` — panels snap into place on first run
- [x] Dynamic resize — viewport and scissor update with window size

**Milestone:** The editor opens with a docked ImGui layout — menu bar at the top, viewport in the centre, scene tree on the left, inspector on the right. Panels are stable and resize correctly. ✅

---

### Phase 6 — engine.scene.dll
**Goal:** Load a transform hierarchy and display entity names in the editor's scene tree panel.

- [x] Implement `IScene` in `engine/scene/src/scene_manager.cpp`
  - [x] `CreateEntity(const char* name)` → `EntityId`
  - [x] `DestroyEntity(EntityId)`
  - [x] `SetParent(EntityId child, EntityId parent)`
  - [x] `GetWorldTransform(EntityId)` → `Mat4`
  - [x] `GetChildren(EntityId, EntityId* outBuf, uint32_t* outCount)`
- [x] Add a `TransformComponent` to every entity via `engine.core`'s ECS
- [x] Update `DrawSceneTree()` to call `IScene::GetChildren` recursively and render with `ImGui::TreeNode`
- [x] Update `DrawInspector()` to show the selected entity's transform as `ImGui::DragFloat3` widgets
- [x] Add unit tests for scene hierarchy and transform queries

**Milestone:** Entities appear in the scene tree, can be selected, and their transforms edited in the inspector. ✅

---

### Phase 7 — game.dll & Hot Reload
**Goal:** Gameplay code lives in a separate DLL that can be recompiled and reloaded while the editor is running.

- [x] Define `IGameModule` in `shared/include/i_game_module.hpp`
- [x] Implement `engine.scripting.dll`
  - [x] `LoadGame(const char* dllPath)`
  - [x] `UnloadGame()`
  - [x] `ReloadGame()` — copy to timestamped temp path, unload old, load new
  - [x] File watcher thread — polls `game.dll` last-write time every 500ms
- [x] Implement `game.dll` with a stub `IGameModule`
- [x] State preservation across reloads via fixed-size POD `StateBlob`

**Milestone:** Recompiling `game.dll` while the editor runs triggers an automatic reload within one second. State is preserved across the reload boundary. ✅

---

### Phase 8 — engine.physics.dll & engine.audio.dll

**Physics:**
- [x] Integrate [Jolt Physics](https://github.com/jrouwe/JoltPhysics) (MIT licence) via vcpkg
- [x] Expose `IPhysics` — `CreateBody`, `DestroyBody`, `SetVelocity`, `Step(float dt)`, `GetTransform(bodyId)`, `SetGravity`
- [x] Support box, sphere, and capsule shapes
- [x] Separate physics and scene transforms — sync manually in the main loop

**Audio:**
- [x] Integrate [miniaudio](https://miniaud.io/) (single-header, MIT) via vcpkg
- [x] Expose `IAudio` — `LoadAsset`, `PlaySound`, `StopSound`, `SetSoundPosition`, `SetListenerTransform`, `SetMasterVolume`
- [x] 3D positional audio with listener transform
- [x] Engine-managed sound instance lifetime via `SoundID`

**Milestone:** Physics simulation running with Jolt, 3D audio via miniaudio. ✅ *(Test count as of Phase 8: 158 in `engine.tests`, 166 total. Current count after Phases 10–11 + housekeeping: 230 in `engine.tests` + 13 in `engine.soak` = 243 total.)*

---

### Phase 9 — Real Geometry in the Viewport ✅

- [x] Define `Vertex` struct (position + normal + packed RGBA) and `MeshHandle` in `shared/include/types.hpp`
- [x] Add `IRenderer::UploadMesh`, `IRenderer::DrawMesh`, `IRenderer::DestroyMesh` to `i_renderer.hpp`
- [x] Implement in `d3d12_renderer.cpp` — vertex/index buffer upload via upload heap, root signature with 48 root constants (world/view/proj matrices), PSO, depth buffer on offscreen render target
- [x] HLSL shader in `engine/renderer/src/mesh_shader.hlsl` with `row_major` cbuffer qualifiers
- [x] Free-flying `EditorCamera` (`editor/src/editor_camera.hpp/.cpp`) — right-click + WASD + Q/E
- [x] Editor UI refactored into a panel system (`IPanel` → `SceneTreePanel`, `InspectorPanel`, `ViewportPanel`, `PerformancePanel`) under `editor/src/panels/`
- [x] Performance panel — 120-sample ring buffer for CPU frame time, GPU timestamp plumbing (D3D12 timestamp queries with one-frame readback delay)
- [x] `ScopedModule<T>` RAII DLL loader in `shared/include/module_loader.hpp`
- [x] `GameContext` POD struct wired through `IGameModule::Init` for hot-reload
- [x] `game.dll` creates physics box + floor, syncs physics transform to scene, uploads and draws a cube mesh each frame
- [x] Shutdown order documented and correct: scripting (→ `DestroyMesh`) before renderer

**Key lessons:**
- HLSL cbuffers require `row_major` qualifiers for matrix data
- Camera basis: `forward × worldUp` → right, `right × forward` → up; negate forward Z for −Z convention
- Shutdown crash: modules holding GPU resources must be destroyed before `renderer->Shutdown()`

**Milestone:** A physics-driven cube falls onto a floor, rendered in the viewport with a controllable editor camera. Scene tree and inspector reflect the scene entities. 166 unit tests passing in `engine.tests`, 174 total. ✅

---

## Fixes & Next Steps

Fourth code analysis run on 2026-07-13 at commit `3ced07d`. Phases 10 and 11 are complete. Items below incorporate findings from that review. Items carried from the third review (2026-07-10, commit `9b36927`) are noted where still open.

---

### Immediate fixes (do before any Phase 10 work)

These are latent correctness bugs that are invisible with the current two-entity flat scene but will corrupt behaviour the moment real content arrives.

#### F1. Fix GPU timestamp placement *(renderer)*
Both timestamps (`BeginQuery` for start and end) are recorded after all frame work completes, so the GPU time shown in the performance panel measures nothing meaningful. Every renderer decision from Phase 10 onward will be judged against this number — fix it first.

- [x] Move the begin timestamp `EndQuery` call into `BeginFrame` (before any work is submitted)
- [x] As part of this fix, fold the resolve command list away — the end timestamp + resolve can live at the tail of the transition list, removing one submission per frame and ~30 lines of allocator pairs (see §5.4 of the analysis)

#### F2. Fix scene-tree recursion bug *(editor / scene)*
`SceneTreePanel::DrawNode` uses a `static` visited-set or depth counter that persists across calls. Any hierarchy two levels deep silently stops rendering its subtree.

> ⚠️ **Phantom-fixed** — commit `dd05b16` only updated the `GetChildren` call signature. `scene_tree_panel.cpp:27` still declares `static EntityID children[256]` and recurses at `:42`. The checkbox below was incorrect; this bug is still live.

- [x] Replace the `static EntityID children[256]` in `DrawEntityNode` with a local array (or collect-then-recurse), so sibling state doesn't bleed across recursive calls
- [x] Add a two-level hierarchy test where a node with children has a later sibling — this is the case that exposes the bug and would have caught the phantom fix

#### F3. Fix `GetChildren` capacity parameter *(scene)*
`IScene::GetChildren` accepts a capacity but writes past it for large child counts — an unbounded buffer write waiting for a scene with more than the buffer size allows.

- [x] Respect the capacity parameter; clamp writes to `min(actualCount, capacity)`

#### F4. Fix inspector local/world mix-up *(editor)*
The inspector reads world transform data but labels and edits it as if it were local. For a flat scene this is invisible; for any parented entity the values will be wrong.

- [x] Use local transform for display and edit; only use world transform for read-only display if desired

#### F5. Add `SetParent` cycle guard *(scene)*
`SetParent(child, parent)` does not check whether `parent` is already a descendant of `child`, which would create an infinite loop in any traversal.

- [x] Before reparenting, walk up from `parent` and reject if `child` is found

#### F6. Fix audio double-uninit *(audio)*
`AudioModule::Shutdown` calls `ma_engine_uninit` twice under certain error paths, which is a real crash.

- [x] Guard with a flag or restructure the init/shutdown paths so uninit is called exactly once

#### F7. Fix uninitialized `char name[64]` in scene tree *(editor / scene)*
`SceneTreePanel` passes an uninitialized buffer to `GetEntityName`; `GetEntityName` leaves it untouched for unknown entities. The panel then displays garbage.

- [x] Write an empty string (`buf[0] = '\0'`) on the early-out in `GetEntityName`

#### F8. Fix vertex-welding UV equality bug *(cooker / obj_parser)*
`WeldKey` comparison in `obj_parser.cpp` does not include `uvIdx`, so two vertices at the same position and normal but different UV coordinates are incorrectly collapsed into one. This corrupts UV coordinates at texture seams — visible as stretching or tearing on any mesh with hard edges.

- [x] Add `uvIdx` to the `WeldKey` equality check (one condition change)
- [x] Add a regression test: a mesh with a UV seam (same position/normal, different UV) must produce two distinct vertices after welding
- [x] While here, fix `ParseFaceVertex` to return the UV index alongside pos/norm — the caller currently re-parses the same token to recover it (see §5.1 of the analysis), which is ~15 lines of dead code

#### F9. Fix D3D12 texture row-pitch alignment *(renderer)*
`UploadTexture` copies pixel data row-by-row without honoring the 256-byte row-pitch alignment D3D12 requires for upload heaps. Any texture whose width is not a multiple of 64 pixels (i.e., 256 / 4 bytes per pixel) will display corrupted on GPU.

- [x] Replace the single `memcpy` with a per-row copy loop: `dst_row = uploadPtr + row * alignedPitch`, `src_row = pixels + row * width * 4`, where `alignedPitch = ALIGN(width * 4, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT)`
- [x] Add a test (or RenderDoc verification) using a texture width that is *not* a multiple of 64 — e.g. 100×100 — and confirm it renders without corruption

#### F10. Fix EventBus thread safety *(engine.core)*
The `AssetWatcher` background thread now calls `EventBus::Publish` while the main thread calls `Subscribe`/`Unsubscribe` during game reload. There is no synchronization. This is a live data race.

- [x] **Decide the threading contract** first: either (a) add an SRWLOCK inside `EventBus` so Publish/Subscribe/Unsubscribe are individually atomic, or (b) have the background thread enqueue events into a lock-free ring buffer and drain them on the main thread at the top of the frame
- [x] Document the chosen contract as a comment on `EventBus` (and in `event_bus.hpp`)
- [x] After deciding, write the concurrent hot-reload stress test (4c below) against the new contract

#### F11. Delete the stale `event_bus.hpp` duplicate *(engine.core)*
A stale copy of `event_bus.hpp` lives in `engine/core/src/events/` while the canonical one is in `shared/include/`. Any file including via the long `../../../../` relative path silently diverges when either copy is edited.

- [x] Delete `engine/core/src/events/event_bus.hpp`
- [x] Normalize all `#include` paths to `"event_bus.hpp"` (resolved via `target_include_directories`)

---

### Priority 3 — Build & architecture cleanup

#### 3a. Evict `i_panel.hpp` from `engine.interfaces`
`editor/src/panels/i_panel.hpp` is listed as a source of `engine.interfaces`, an interface target that is linked by every module. An editor-private panel header has no business in a target that the renderer and physics DLLs link against.

- [x] Remove `i_panel.hpp` from `engine.interfaces` sources in `CMakeLists.txt`
- [x] Add it directly to the editor target's private sources

#### 3b. Split `engine.core.resources` as a shared OBJECT library
`mesh_loader.cpp`, `texture_loader.cpp`, `mesh_registry.cpp`, and `texture_registry.cpp` are currently compiled separately into both `editor.exe` and `game.dll`. This means ~120 lines of registry logic are duplicated across binaries and must be kept in sync manually.

- [x] Create an `engine.core.resources` OBJECT library containing the four resource TUs
- [x] Link it into both the editor and game targets instead of recompiling the sources

#### 3c. Unify cooker cook functions — no duplication
`AssetWatcher::CookObj` (in `asset_watcher.cpp`) and the cooker's `main.cpp` both implement OBJ → `.noxmesh` cooking with ~40 lines of near-identical code. The design doc's explicit promise was "same function used by `engine.cooker.exe` — no duplication."

- [x] Extract `cook_obj_to_noxmesh(const char* src, const char* dst)` into a shared source file in `tools/cooker/src/`
- [x] Have `AssetWatcher` call it; have the cooker `main.cpp` call it
- [x] While doing this, teach the cooker CLI to also accept image extensions (`.png`, `.jpg`, `.jpeg`, `.tga`) so texture cooking isn't editor-only — this is currently a gap that makes CI batch pre-cooking impossible for textures

#### 3d. Fix registry teardown ownership
`game.dll`'s `IGameModule::Shutdown` currently destroys mesh and texture handles that belong to the registries owned by `EditorApp`. The game module should release only the assets it explicitly loaded; the editor-owned registries handle their own teardown.

- [x] Audit `game_module.cpp::Shutdown` — remove any `DestroyMesh`/`DestroyTexture` calls on handles the game did not load outside the registries
- [x] Document the ownership rule in a comment on `GameContext`

#### 3e. Document and assert `UploadMesh` frame-safety contract
The mechanism is correct (dedicated `m_uploadAllocator`/`m_uploadList`) but `i_renderer.hpp` still has no documentation and no assert on when `UploadMesh` is safe to call.

- [x] Add a comment to `IRenderer::UploadMesh` stating the contract: safe to call outside `BeginOffscreen`/`EndOffscreen`, never mid-frame
- [x] Add a debug assert in `D3D12Renderer::UploadMesh` that fires if called while a frame is in-flight

---

### Priority 4 — Stability additions

#### 4a. Extend the physics regression baseline to a trajectory
The current baseline checks position after exactly 60 steps. A single-frame snapshot can miss slow numerical drift from solver-iteration or step-count changes.

- [x] Capture positions at steps 60, 120, 300, and 600 (1s, 2s, 5s, 10s) in `test_physics_baseline.cpp`
- [x] Check each checkpoint stays within tolerance (~20 lines of additions)

#### 4b. Add an integrated editor soak test
The existing soak tests each DLL in isolation. An integrated test driving the full module-loading sequence with thousands of fixed-dt frames catches interaction bugs the isolated tests structurally cannot. This is also the "second host" that forces the `IRenderer` call-sequence contract to be written down (see §5.3 of the analysis).

- [x] Add `test_integrated_soak.cpp` to `engine.soak` — load all modules, run 10,000 frames with fixed dt, tick physics/audio/scripting together, resize the offscreen target mid-run
- [x] Add a comment block on `IRenderer` stating the required call sequence (`BeginFrame → Clear → BeginOffscreen → … → EndFrame`) and debug asserts on state transitions before writing this test
- [x] Note: requires a real window/GPU — probe and skip on headless runners the same way audio tests do

#### 4c. Tighten the hot-reload race regression test
The scripting soak tests `LoadGame`/`Tick`/`UnloadGame` sequentially. It covers handle leaks but not the actual watcher-vs-reload race. **Now urgent** — the engine has a real background producer (`AssetWatcher` → `EventBus` → registries) racing real main-thread consumers. Resolve F10 first, then write this test against the chosen threading contract.

- [x] Add a concurrent hot-reload stress test: live `AssetWatcher`, main thread calling `ReloadGame()` in a loop, second thread calling `SetFileTime` to simulate file changes
- [x] Add a UV-seam regression test alongside it (see F8)

#### 4d. Add a crash handler to the editor
`SetUnhandledExceptionFilter` + `MiniDumpWriteDump` writing a `.dmp` on crash. More important now that the editor executes GPU work driven by hot-reloaded game code.

- [x] Add `editor/src/crash_handler.cpp` — install the filter in `main()` before any DLL loads
- [x] Write `.dmp` to `%TEMP%/nox_crash_<timestamp>.dmp`

#### 4e. Wire `engine.asan` + `engine.soak` into CI *(carried three reviews)*
Both exist and both are invisible to automation: the CI build step doesn't build them and ctest excludes soak with no compensating job. This is the cheapest remaining stability win — both targets already work, the CI yaml just doesn't reference them.

- [x] Add a nightly (or `development`-branch-only) CI job that builds and runs both `engine.asan` and `engine.soak`

---

### Housekeeping (any idle moment)

*Carried items (none of these have been started):*
- [ ] Migrate `sandbox/src/main.cpp` to `ScopedModule` — still the only file using the old raw `LoadLibraryA`/`GetProcAddress` pattern (~30 lines → ~6)
- [x] Remove the debug `printf` block in `EditorCamera::Update` (Space key path) — it spams the console during normal editing
- [x] `#ifdef` the shader debug flags (`/Od /Zi`) and the DLL-relative shader path behind `_DEBUG` / a CMake option
- [x] Delete the empty `target_compile_definitions` stub in `tests/CMakeLists.txt` (has a "remove after capturing" comment; the capture was done)
- [x] Fix `UploadMesh` partial-failure leak — if the index-buffer upload fails after the vertex buffer succeeded, add `mesh = {}` on the failure path

*New items from 2026-07-13 review:*
- [x] Fix the shader normal transform — `mesh_shader.hlsl:40` transforms normals with `gWorld`, which is wrong under non-uniform scale; it should use the inverse-transpose of the world matrix. Latent until an entity is non-uniformly scaled
- [x] Fix `AssetWatcher::Init` return value — `editor_ui.cpp:30` ignores the return value; a watcher failure is silent
- [x] Fix `AssetWatcher::Shutdown` thread handle leak — `asset_watcher.cpp:57-58` closes the thread handle even on `WaitForSingleObject` timeout, leaving the thread running against a destroyed object
- [x] Show cooked textures in the Assets panel — `assets_panel.cpp:34` lists only `.noxmesh` files; cooked `.noxtex` assets are invisible in the panel that exists to show cooked assets
- [x] Remove unused `stb_impl.cpp` from the cooker's `CMakeLists.txt` — the cooker compiles it but never calls any `stb_image` function
- [x] Document the three run-from-`bin/` requirements (`game.dll`, `mesh_shader.hlsl`, `assets/`) in a comment or README section; derive paths from the module location once the engine matures
- [x] Update the Phase 8 milestone test count in this document — it still says "158 (166 total)" but the suite is now at 230 (`engine.tests`) + 8 (`engine.soak`) = 238 total

---

### Priority 5 — Long term

- **Static analysis in CI** — add `clang-tidy` or MSVC `/analyze` as a non-blocking job. The case is stronger now: F2 (static-in-recursion) survived a "fix" commit and three reviews because it was never caught mechanically. `/analyze` flags exactly the `static` local-in-recursive-function pattern. A non-blocking analysis job would have caught this automatically
- **`PhysicsModule::Shutdown` global state** — `Factory::sInstance` is not ref-counted; `Init`→`Shutdown`→`Init` in the same process is not clean. Fine now; revisit if a "restart simulation" feature is ever added.
- **`UploadMesh` frame-safety contract** — document and assert whether `UploadMesh` is safe mid-frame before streaming uploads or a second renderer host are attempted

---

## Asset Pipeline Architecture

Source assets (`.obj`, and later `.gltf`) are never loaded by the runtime engine directly. Instead, they are processed offline by a cooker into a compact binary format (`.noxmesh`). The engine only ever reads `.noxmesh` files. This mirrors how production engines like Unreal work: source files are inputs to a pipeline, not what ships or runs.

```
Source asset (.obj / .gltf)
        │
        ▼
  [Asset Cooker]              ← engine.cooker.exe  OR  AssetWatcher in editor
        │  writes
        ▼
  .noxmesh (binary)           ← only format the runtime loads
        │
        ▼
  MeshLoader::Load()          ← fread → Vertex[] + uint32_t[] → UploadMesh
        │
        ▼
  IRenderer::UploadMesh       ← unchanged GPU upload path
```

### `.noxmesh` File Format

Fixed-size header followed by tightly packed vertex and index data. No dynamic offsets, no string tables, no parsing — loading is two `fread` calls.

```
[ NoxMeshHeader ]   — 16 bytes, always at byte 0
[ Vertex[] ]        — vertexCount × sizeof(Vertex) bytes
[ uint32_t[] ]      — indexCount  × sizeof(uint32_t) bytes
```

```cpp
// shared/include/nox_mesh.hpp
constexpr uint32_t NOX_MESH_MAGIC   = 0x584F4E4D; // 'MNOX' little-endian
constexpr uint32_t NOX_MESH_VERSION = 1;

struct NoxMeshHeader {
    uint32_t magic;        // reject corrupt / wrong-format files immediately
    uint32_t version;      // bump on incompatible format changes
    uint32_t vertexCount;
    uint32_t indexCount;
    // 16 bytes — naturally aligned, no padding needed
};
```

Bumping `NOX_MESH_VERSION` and re-running the cooker is sufficient to handle format changes. No migration code needed at this stage.

### Asset Cooker (`engine.cooker.exe`)

Standalone command-line tool. Reads a source asset, writes a `.noxmesh`. The runtime engine has no dependency on this target.

```
engine.cooker.exe cube.obj assets/cube.noxmesh
```

Used in two ways:
- **CI / batch** — pre-cook all assets before a build so the shipped game never cooks at runtime
- **Implicitly via the editor** — the `AssetWatcher` calls the same cooking function when it detects a new or modified source asset

### Asset Watcher (editor)

A background thread in the editor polls the `assets/` directory for new or modified source files, mirrors the `scripting_module` file-watcher pattern. When a change is detected:

1. Cook the source asset → `.noxmesh` (same function used by `engine.cooker.exe`)
2. Emit `AssetUpdatedEvent` on the `EventBus`
3. `game.dll` receives the event and reloads the mesh via `UploadMesh` / `DestroyMesh`

This gives transparent hot-reload of assets while the editor is running — dropping a new `.obj` into the assets folder is enough.

```
AssetWatcher (background thread)
    │  detects .obj added / modified
    ▼
cook_obj_to_noxmesh()       ← shared function, no duplication
    │  writes .noxmesh
    ▼
EventBus::Emit(AssetUpdatedEvent{ path })
    │
    ▼
game.dll reloads mesh via UploadMesh / DestroyMesh
```

### Project Layout additions

```
/
├── shared/
│   └── include/
│       ├── nox_mesh.hpp        # NoxMeshHeader, magic, version constant
│       └── mesh_loader.hpp     # MeshLoader::Load() — runtime .noxmesh reader
│
├── tools/
│   └── cooker/
│       ├── CMakeLists.txt      # engine.cooker.exe target
│       └── src/
│           ├── main.cpp        # CLI entry point — argv[1]=src, argv[2]=dst
│           ├── obj_parser.cpp  # OBJ → Vertex[] + uint32_t[]
│           └── obj_parser.hpp
│
├── editor/
│   └── src/
│       ├── asset_watcher.cpp/.hpp   # background thread, polls assets/
│       └── panels/
│           └── assets_panel.cpp/.hpp  # shows cooked assets, triggers manual recook
│
└── assets/                     # source assets (.obj) + cooked output (.noxmesh)
```

---

## Phase 10 — Asset Pipeline & Multiple Meshes

The engine can upload and draw one hardcoded cube. This phase builds the full asset pipeline described above and replaces all hardcoded geometry with file-loaded meshes.

**Step 1 — Format & runtime loader**
- [x] Add `shared/include/nox_mesh.hpp` — `NoxMeshHeader`, `NOX_MESH_MAGIC`, `NOX_MESH_VERSION`
- [x] Add `shared/include/mesh_loader.hpp` + `engine/core/src/mesh_loader.cpp` — `MeshLoader::Load(const char* path, IRenderer*)` → `MeshHandle`; validates magic + version, returns `INVALID_MESH` on any failure
- [x] Document and assert the `IRenderer::UploadMesh` frame-safety contract (call only outside `BeginOffscreen`/`EndOffscreen`) before adding any streaming path
- [x] Add a test that writes a hand-crafted `.noxmesh` to a temp file, loads it via `MeshLoader::Load`, and checks the returned handle is valid and vertex/index counts match

**Step 2 — Cooker tool**
- [x] Add `tools/cooker/CMakeLists.txt` — `engine.cooker.exe` target, links against `engine.interfaces` and `engine.core.objects`
- [x] Implement `obj_parser.cpp` — minimal OBJ parser (positions, normals, indices only; no MTL), produces `Vertex[]` + `uint32_t[]` consumable by `UploadMesh`
- [x] Implement `main.cpp` — reads `argv[1]` (`.obj`), writes `argv[2]` (`.noxmesh`) via `NoxMeshHeader` + raw `fwrite`
- [x] Add a round-trip test: cook a known `.obj` with the parser, load the resulting `.noxmesh` with `MeshLoader`, verify vertex count and a sample position value

**Step 3 — Editor asset watcher**
- [x] Add `editor/src/asset_watcher.cpp/.hpp` — background thread polling `assets/` every 500 ms using `FILETIME` (same pattern as scripting watcher); calls `cook_obj_to_noxmesh()` on new/modified `.obj` files
- [x] Emit `AssetUpdatedEvent{ char path[256] }` on the `EventBus` after a successful cook
- [x] Add `editor/src/panels/assets_panel.cpp/.hpp` — lists cooked assets in `assets/`, shows last-cooked timestamp, provides a "Recook All" button
- [x] Wire `AssetWatcher` into `EditorApp` startup/shutdown alongside the existing module lifecycle

**Step 4 — Replace hardcoded geometry**
- [x] Add `assets/cube.obj` and `assets/floor.obj` source files
- [x] Pre-cook both to `assets/cube.noxmesh` and `assets/floor.noxmesh` (run cooker once manually or via a CMake custom command)
- [x] Update `game.dll` to load meshes via `MeshLoader::Load` at `Init` time rather than generating vertex data in code
- [x] Verify in RenderDoc that both meshes show correct geometry; confirm no descriptor heap misuse

**Milestone:** Two meshes loaded from `.noxmesh` files are visible in the viewport. Dropping a new `.obj` into `assets/` while the editor is running cooks and hot-reloads it automatically within one second. The game module references meshes by path, not by generated vertex data.

---

## Phase 11 — Textures & Materials ✅

**Goals:**
- [x] Add `TextureHandle` / `INVALID_TEXTURE` to `shared/include/types.hpp`
- [x] Add `uv[2]` to `Vertex` struct; bump `NOX_MESH_VERSION` to 2
- [x] Add `IRenderer::UploadTexture` / `DestroyTexture`; implement in `d3d12_renderer.cpp` via upload heap → default heap copy, SRV in shader-visible descriptor heap
- [x] Extend root signature to 3 slots: matrices (VS), SRV descriptor table (PS), packed RGBA tint (PS)
- [x] Update HLSL — UV in VSIn/VSOut, `Texture2D` + static linear-wrap sampler, PS samples texture × vertex colour × tint
- [x] `Material` struct (`TextureHandle` + `uint32_t tint`) replaces raw `TextureHandle` in `DrawMesh`
- [x] 1×1 white fallback texture — untextured meshes render with vertex colour only
- [x] `stb_image` via vcpkg — `stb_impl.cpp` in cooker and editor (one TU per binary)
- [x] `.noxtex` binary format (`shared/include/nox_tex.hpp`) — 16-byte header + raw RGBA8 pixels
- [x] `TextureLoader::Load` — reads `.noxtex`, calls `UploadTexture`
- [x] `TextureRegistry` — maps paths to `TextureHandle`, deduplicates loads, `MarkStale`/`FlushPending` for GPU-safe hot-reload; `ForEach` for iteration
- [x] `AssetWatcher` extended — cooks PNG/JPG/JPEG/TGA → `.noxtex` via `stbi_load`; refactored to `ScanPattern` to avoid duplication across asset types
- [x] `TextureRegistry` added to `GameContext` and `EditorApp`; `FlushPending` called before `BeginFrame` alongside mesh registry
- [x] `obj_parser.cpp` — parses `vt` lines, emits UV per vertex with V-flip for D3D12 top-left origin; weld key extended to `(posIdx, normIdx, uvIdx)`
- [x] `cube.obj` and `floor.obj` updated with proper UV coordinates
- [x] Inspector panel — "Materials" collapsing section lists all loaded textures via `TextureRegistry::ForEach`; per-entity assignment deferred to Phase 12
- [x] `test_texture.cpp` — boundary tests for `UploadTexture` null/zero inputs and `TextureLoader` null/bad-magic/wrong-version/zero-dimension inputs

**Unplanned additions:**
- [x] Dedicated `m_uploadAllocator` / `m_uploadList` in `D3D12Renderer` — `UploadToGPU` previously reused frame allocators causing `COMMAND_ALLOCATOR_RESET` GPU errors during hot-reload
- [x] `ScanPattern` helper in `AssetWatcher` — eliminates duplication between mesh and texture scan loops; adding a new asset type is one `ScanPattern` call

**Milestone:** ✅ The cube and floor display separate textures. The Inspector lists all loaded textures. Untextured meshes fall back to white. Dropping a new image into `editor/assets/` cooks and hot-reloads it within one second.

---

## Phase 12 — Material Registry & Per-Entity Assignment

### Design: Materials vs Material Instances

The existing `Material` struct (`TextureHandle` + `uint32_t tint`) is a good low-level draw call descriptor, but it is not shareable or named. This phase introduces two higher-level concepts that mirror how Unreal Engine handles materials:

- **`MaterialAsset`** — a named, reusable material definition stored in the `MaterialRegistry`. Think of this as Unreal's Material asset (the `.uasset` with the node graph). For Nox it is a `Material` (texture + tint) plus a stable `MaterialHandle`. Multiple entities can reference the same `MaterialAsset` by handle; changing the asset updates every entity that uses it.

- **`MaterialInstance`** — an optional per-entity override stored as a `MaterialComponent`. It holds a `MaterialHandle` pointing to a parent `MaterialAsset` **plus** an optional tint override. This mirrors Unreal's Material Instance, which inherits from a parent material but can override scalar/vector parameters per object. An entity with no `MaterialComponent` falls back to the engine's white 1×1 default.

```
MaterialRegistry
  └── MaterialHandle 0  →  MaterialAsset { "stone_wall", tex=3, tint=0xFFFFFFFF }
  └── MaterialHandle 1  →  MaterialAsset { "wood_floor",  tex=7, tint=0xFFFFFFFF }

Entity A  →  MaterialComponent { handle=0, tintOverride=0xFFFFFFFF }   ← stone wall, no tint
Entity B  →  MaterialComponent { handle=0, tintOverride=0xFF4444FF }   ← same material, red tint
Entity C  →  MaterialComponent { handle=1, tintOverride=0xFFFFFFFF }   ← wood floor
Entity D  →  (no MaterialComponent)                                     ← white fallback
```

`DrawMesh` always receives a fully resolved `Material` (texture + final tint). The resolution happens in the render loop: look up the entity's `MaterialComponent`, find the parent `MaterialAsset` in the `MaterialRegistry`, apply the tint override, pass the result to `DrawMesh`. The renderer never sees handles — it stays unchanged.

---

### Goals

- Named, reusable materials shared across any number of entities
- Per-entity tint override without duplicating the full material
- Inspector UI for assigning materials and editing the per-entity tint
- Full transform editing (rotation + scale) in the inspector
- All existing tests still pass; new tests cover every new code path

---

### Checklist

#### Step 1 — `MaterialHandle` and `MaterialAsset` (`shared/include/types.hpp`)
- [x] Add `using MaterialHandle = uint32_t;` and `constexpr auto INVALID_MATERIAL = UINT32_MAX;` alongside the existing handle types
- [x] Add `struct MaterialAsset { char name[64]; Material mat; };` — POD, safe across DLL boundaries; `name` is the human-readable label shown in the inspector

#### Step 2 — `MaterialRegistry` (`engine/core/src/`)
- [x] Add `material_registry.hpp` / `material_registry.cpp` to `engine.core.objects`
- [x] `MaterialHandle Create(const char* name, Material mat)` — registers a new named material, returns its handle; duplicate names are allowed (names are labels, not keys)
- [x] `void Destroy(MaterialHandle)` — removes the entry; entities still holding this handle fall back to the default material at resolve time
- [x] `Material Resolve(MaterialHandle) const` — returns the `Material` for a handle, or the white fallback if the handle is `INVALID_MATERIAL` or has been destroyed
- [x] `void SetMaterial(MaterialHandle, Material mat)` — mutates an existing entry; all entities using this handle see the change next frame automatically (no entity-side update needed)
- [x] `void Rename(MaterialHandle, const char* name)` — updates the display name
- [x] `void ForEach(void(*fn)(MaterialHandle, const MaterialAsset&))` — used by the inspector to populate the material picker list
- [x] `MaterialRegistry` added to `GameContext` and `EditorApp` alongside the existing registries

#### Step 3 — `MaterialComponent` in the ECS (`engine/scene/`)
- [x] Add `struct MaterialComponent { MaterialHandle handle = INVALID_MATERIAL; uint32_t tintOverride = 0xFFFFFFFF; };` to the scene's component list
- [x] Add `IScene::SetMaterial(EntityID, MaterialHandle, uint32_t tintOverride = 0xFFFFFFFF)` to `i_scene.hpp`
- [x] Add `IScene::GetMaterial(EntityID, MaterialHandle* outHandle, uint32_t* outTint)` to `i_scene.hpp`
- [x] Implement both in `scene_manager.cpp` via EnTT add/get on `MaterialComponent`

#### Step 4 — Resolve in the render loop
- [x] In `editor_ui.cpp` (and `game_module.cpp`), replace all hardcoded `Material{}` arguments to `DrawMesh` with a resolve call:
  ```cpp
  MaterialHandle h = INVALID_MATERIAL;
  uint32_t tint = 0xFFFFFFFF;
  m_scene->GetMaterial(entity, &h, &tint);
  Material mat = m_materialRegistry->Resolve(h);
  mat.tint = /* combine base tint with override */ ;
  m_renderer->DrawMesh(mesh, transform, mat);
  ```
- [x] Tint combination rule: multiply the per-channel bytes of the asset tint and the instance tint override (same approach as texture × vertex colour already used in the shader). Helper `CombineTint(uint32_t a, uint32_t b) -> uint32_t` added to `math.hpp`

#### Step 5 — Inspector UI (`inspector_panel.cpp`)
- [x] Replace the read-only texture table with a **material slot** section for the selected entity:
  - Display the current material name (or "None" if `INVALID_MATERIAL`) and its texture filename
  - `ImGui::BeginCombo` listing all entries from `MaterialRegistry::ForEach` by name
  - Selecting an entry calls `IScene::SetMaterial` on the selected entity
  - `ImGui::ColorEdit4` for the per-entity tint override, calling `IScene::SetMaterial` on change
- [x] Add a **"Materials"** panel section (separate from the entity section) listing all entries in the `MaterialRegistry` with rename, delete, and "New Material" (creates a default white material) buttons — this is the global material library view

#### Step 6 — Full transform editing
- [ ] Add `IScene::SetLocalRotation(EntityID, vec3 eulerDegrees)` to `i_scene.hpp`
- [ ] Add `IScene::SetLocalScale(EntityID, vec3)` to `i_scene.hpp`
- [ ] Implement both in `scene_manager.cpp` — write to `TransformComponent` and dirty the world matrix cache
- [ ] Remove `ImGui::BeginDisabled` / `EndDisabled` around rotation and scale `DragFloat3` widgets in the inspector; wire callbacks to the new setters

#### Step 7 — Tests
- [ ] `test_material_registry.cpp` — cover: create/resolve round-trip, resolve after destroy returns fallback, `SetMaterial` mutation visible via resolve, `ForEach` visits all entries, duplicate names allowed
- [ ] `test_scene.cpp` — add: `SetMaterial`/`GetMaterial` round-trip, entity with no `MaterialComponent` returns `INVALID_MATERIAL`, tint override survives a `SetMaterial` call
- [ ] `test_math.cpp` — add: `CombineTint` with known values (white × red = red, white × white = white, 50% grey × 50% grey = ~25% grey)

---

### Milestone

Any number of entities can share a named material from the `MaterialRegistry`. Each entity may independently override its tint without affecting the shared asset. Changing a material asset in the inspector updates every entity using it instantly. Rotation and scale are editable in the inspector. All existing tests pass.