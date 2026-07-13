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
13. [Asset Pipeline Architecture](#asset-pipeline-architecture)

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
target_sources(engine.soak PRIVATE main.cpp test_soak.cpp)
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

**Milestone:** Physics simulation running with Jolt, 3D audio via miniaudio, 158 tests passing in `engine.tests` (166 total including `engine.soak`). ✅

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

Third code analysis run on 2026-07-10 at commit `9b36927`. Phase 9 is complete. Items below are drawn directly from that review.

---

### Immediate fixes (do before any Phase 10 work)

These are latent correctness bugs that are invisible with the current two-entity flat scene but will corrupt behaviour the moment real content arrives.

#### F1. Fix GPU timestamp placement *(renderer)*
Both timestamps (`BeginQuery` for start and end) are recorded after all frame work completes, so the GPU time shown in the performance panel measures nothing meaningful. Every renderer decision from Phase 10 onward will be judged against this number — fix it first.

- [x] Move the begin timestamp `EndQuery` call into `BeginFrame` (before any work is submitted)
- [x] As part of this fix, fold the resolve command list away — the end timestamp + resolve can live at the tail of the transition list, removing one submission per frame and ~30 lines of allocator pairs (see §5.4 of the analysis)

#### F2. Fix scene-tree recursion bug *(editor / scene)*
`SceneTreePanel::DrawNode` uses a `static` visited-set or depth counter that persists across calls. Any hierarchy two levels deep silently stops rendering its subtree.

- [x] Remove the static and pass depth/state as a parameter or local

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

---

### Priority 4 — Stability additions

#### 4a. Extend the physics regression baseline to a trajectory
The current baseline checks position after exactly 60 steps. A single-frame snapshot can miss slow numerical drift from solver-iteration or step-count changes.

- [ ] Capture positions at steps 60, 120, 300, and 600 (1s, 2s, 5s, 10s) in `test_physics_baseline.cpp`
- [ ] Check each checkpoint stays within tolerance (~20 lines of additions)

#### 4b. Add an integrated editor soak test
The existing soak tests each DLL in isolation. An integrated test driving the full module-loading sequence with thousands of fixed-dt frames catches interaction bugs the isolated tests structurally cannot. This is also the "second host" that forces the `IRenderer` call-sequence contract to be written down (see §5.3 of the analysis).

- [ ] Add `test_integrated_soak.cpp` to `engine.soak` — load all modules, run 10,000 frames with fixed dt, tick physics/audio/scripting together, resize the offscreen target mid-run
- [ ] Add a comment block on `IRenderer` stating the required call sequence (`BeginFrame → Clear → BeginOffscreen → … → EndFrame`) and debug asserts on state transitions before writing this test
- [ ] Note: requires a real window/GPU — probe and skip on headless runners the same way audio tests do

#### 4c. Tighten the hot-reload race regression test
The scripting soak tests `LoadGame`/`Tick`/`UnloadGame` sequentially. It covers handle leaks but not the actual watcher-vs-reload race.

- [ ] Add a concurrent hot-reload stress test: watcher thread live, main thread calling `ReloadGame()` in a loop, second thread calling `SetFileTime` to simulate file changes

#### 4d. Add a crash handler to the editor
`SetUnhandledExceptionFilter` + `MiniDumpWriteDump` writing a `.dmp` on crash. More important now that the editor executes GPU work driven by hot-reloaded game code.

- [ ] Add `editor/src/crash_handler.cpp` — install the filter in `main()` before any DLL loads
- [ ] Write `.dmp` to `%TEMP%/nox_crash_<timestamp>.dmp`

#### 4e. Wire `engine.asan` + `engine.soak` into CI
Both exist and both are invisible to automation: the CI build step doesn't build them and ctest excludes soak with no compensating job.

- [ ] Add a nightly (or `development`-branch-only) CI job that builds and runs both `engine.asan` and `engine.soak`

---

### Housekeeping (any idle moment)

- [ ] Migrate `sandbox/src/main.cpp` to `ScopedModule` — still the only file using the old raw `LoadLibraryA`/`GetProcAddress` pattern (~30 lines → ~6)
- [ ] Remove the debug `printf` block in `EditorCamera::Update` (Space key path) — it spams the console during normal editing
- [ ] `#ifdef` the shader debug flags (`/Od /Zi`) and the DLL-relative shader path behind `_DEBUG` / a CMake option
- [ ] Remove `editor/src/panels/i_panel.hpp` from `engine.interfaces` sources — it's an editor-private header that blurs the layering the target exists to enforce
- [ ] Delete the empty `target_compile_definitions` stub in `tests/CMakeLists.txt` (has a "remove after capturing" comment; the capture was done)
- [ ] Fix `UploadMesh` partial-failure leak — if the index-buffer upload fails after the vertex buffer succeeded, add `mesh = {}` on the failure path

---

### Priority 5 — Long term

- **Static analysis in CI** — add `clang-tidy` or MSVC `/analyze` as a non-blocking job; the recursion and double-free class of bugs found in this review are exactly what `/analyze` flags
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

## Phase 10 — Asset Pipeline & Multiple Meshes ✅

The engine can upload and draw one hardcoded cube. This phase builds the full asset pipeline described above and replaces all hardcoded geometry with file-loaded meshes.

**Step 1 — Format & runtime loader**
- [x] Add `shared/include/nox_mesh.hpp` — `NoxMeshHeader`, `NOX_MESH_MAGIC`, `NOX_MESH_VERSION`
- [x] Add `shared/include/mesh_loader.hpp` + `engine/core/src/resources/mesh_loader.cpp` — `MeshLoader::Load(const char* path, IRenderer*)` → `MeshHandle`; validates magic + version, returns `INVALID_MESH` on any failure
- [x] Document and assert the `IRenderer::UploadMesh` frame-safety contract (call only outside `BeginOffscreen`/`EndOffscreen`) before adding any streaming path
- [x] Add a test that writes a hand-crafted `.noxmesh` to a temp file, loads it via `MeshLoader::Load`, and checks the returned handle is valid and vertex/index counts match

**Step 2 — Cooker tool**
- [x] Add `tools/cooker/CMakeLists.txt` — `engine.cooker.exe` target, links against `engine.interfaces` and `engine.core.objects`
- [x] Implement `obj_parser.cpp` — minimal OBJ parser (positions, normals, indices only; no MTL), produces `Vertex[]` + `uint32_t[]` consumable by `UploadMesh`; per-triangle winding correction via geometric normal dot product
- [x] Implement `main.cpp` — reads `argv[1]` (`.obj`), writes `argv[2]` (`.noxmesh`) via `NoxMeshHeader` + raw `fwrite`
- [x] Add a round-trip test: cook a known `.obj` with the parser, load the resulting `.noxmesh` with `MeshLoader`, verify vertex count and a sample position value

**Step 3 — Editor asset watcher**
- [x] Add `editor/src/asset_watcher.cpp/.hpp` — background thread polling `editor/assets/` every 500 ms using `FILETIME`; calls `CookObj()` on new/modified `.obj` files, writes `.noxmesh` to `assets/` output directory
- [x] Emit `AssetUpdatedEvent{ char path[256] }` on the `EventBus` after a successful cook
- [x] Add `editor/src/panels/assets_panel.cpp/.hpp` — lists cooked assets in `assets/`, shows last-cooked timestamp, provides a "Recook All" button
- [x] Wire `AssetWatcher` into `EditorApp` startup/shutdown alongside the existing module lifecycle

**Step 4 — Replace hardcoded geometry**
- [x] Add `editor/assets/cube.obj` and `editor/assets/floor.obj` — engine primitives, cooked automatically on first run
- [x] Cooked to `assets/cube.noxmesh` and `assets/floor.noxmesh` by `AssetWatcher` on startup
- [x] Updated `game.dll` to load meshes via `MeshRegistry` rather than generating vertex data in code
- [x] Both meshes visible in viewport with correct geometry and normals

**Unplanned additions discovered during implementation:**
- [x] **`MeshRegistry`** (`shared/include/mesh_registry.hpp` + `engine/core/src/resources/mesh_registry.cpp`) — maps cooked `.noxmesh` paths to GPU handles; centralises mesh lifetime management, deduplicates loads, and provides `MarkStale`/`FlushPending` for GPU-safe hot-reload. Added to `GameContext` so `game.dll` accesses it without owning handles directly.
- [x] **Winding correction in cooker** — `obj_parser.cpp` computes the geometric normal per triangle via cross product and compares against the authored vertex normal; flips index winding (swap indices 1 and 2) only when `dot(geoNormal, authoredNormal) < 0`. Handles mixed-winding OBJ files and files with no normals correctly.
- [x] **Dedicated upload allocator in `D3D12Renderer`** — `UploadToGPU` previously reused `m_commandAllocators[0]`, causing `COMMAND_ALLOCATOR_RESET` GPU errors when `FlushPending` triggered a mesh reload between frames. Added `m_uploadAllocator` / `m_uploadList` exclusively for `UploadToGPU`, completely separate from per-frame rendering allocators.
- [x] **`FlushPending` moved to `EditorApp::RunLoop`** — called once per frame before `BeginFrame`, not inside `GameModule::Update`, so the GPU is guaranteed to be between frames when old mesh handles are destroyed.
- [x] **Source/output asset directory split** — source `.obj` files live in `editor/assets/` (never shipped); cooked `.noxmesh` files live in `assets/` at project root (read by both editor and standalone game). Paths baked at compile time via `NOX_ASSET_SOURCE_DIR` / `NOX_ASSET_OUTPUT_DIR` CMake defines.
- [x] **`test_mesh_registry.cpp`** — 10 tests covering null guards, duplicate path caching, path normalisation, Get before/after Load, MarkStale+FlushPending reload cycle, Shutdown destroying all handles, and multiple distinct paths.
- [x] **`test_winding.cpp`** — 6 tests verifying per-triangle winding correction; covers CCW kept, CW flipped, floor plane, mixed-winding mesh, and no-normal fallback.

**Milestone:** ✅ Two meshes loaded from `.noxmesh` files are visible in the viewport. Dropping a modified `.obj` into `editor/assets/` while the editor is running cooks and hot-reloads it automatically within one second. The game module references meshes by path through `MeshRegistry`, not by generated vertex data.

---

## Phase 11 — Textures & Materials

**Goals:**
- Add `TextureHandle` to `shared/include/types.hpp` (same `uint32_t` handle pattern as `MeshHandle`)
- Add `IRenderer::UploadTexture(const uint8_t* rgba, uint32_t w, uint32_t h)` → `TextureHandle` and `IRenderer::DestroyTexture`
- Implement in `d3d12_renderer.cpp` — 2D texture via upload heap → default heap copy, SRV in the CBV/SRV/UAV descriptor heap
- Extend the root signature to bind the texture SRV; extend the HLSL shader to sample it
- Add a simple material concept: a struct holding `TextureHandle` + tint colour, passed as root constants alongside the transform
- Load a 1×1 white fallback texture so untextured meshes still render cleanly
- Add a test that uploads a 4×4 RGBA checkerboard and verifies the handle is non-zero

**Milestone:** The cube in the viewport displays a texture. The inspector shows the entity's material slot. Untextured entities fall back to white.