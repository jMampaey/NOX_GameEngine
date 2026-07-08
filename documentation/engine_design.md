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
11. [Phase 9 — Real Geometry in the Viewport](#phase-9--real-geometry-in-the-viewport)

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
│       ├── math.hpp
│       └── types.hpp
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

Phases 0–8 are complete. All milestones met and verified by the test suite.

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

## Fixes & Next Steps

Second code analysis run on 2026-07-08 at commit `b256a06`. All 16 of the previous 17 tracked items are resolved — only CI remains open. This round's findings are a different category: complexity reduction, gap-closing, and instrumentation rather than bug fixes.

---

### Priority 1 — Close the CI gap

The one surviving item from the previous backlog. Every other stability tool is only as good as "does it actually run on every push."

- [ ] Add `.github/workflows/ci.yml` — `cmake --preset debug && cmake --build --preset debug && ctest`
- [ ] Run `engine.soak` and `engine.asan` on a schedule (not every push — they're too slow), or gate them on the `release` preset only

---

### Priority 2 — Simplifications (do before adding more modules)

#### 2a. Extract the DLL-load helper
The same 6–8 line `LoadLibraryA` / `GetProcAddress` / error-check pattern appears seven times in `editor/src/main.cpp`, twice in `sandbox/src/main.cpp`, and once per test file across nearly every file in `tests/`. Any change to error format, retry logic, or cleanup has to be applied in a dozen places by hand. It also leaks handles on early-return failure paths — if the renderer's `GetProcAddress` fails, the already-loaded platform DLL is never freed (harmless at process exit, but a real problem if this pattern is ever reused in a longer-lived context like "reload all engine DLLs").

A small RAII wrapper or template helper would collapse each site to one line and fix the leak as a side effect:

```cpp
// Proposed helper (shared/include/module_loader.hpp)
template<typename T>
struct ScopedModule {
    HMODULE     lib     = nullptr;
    T*          ptr     = nullptr;
    void(*destroy)(T*) = nullptr;

    bool Load(const char* dll, const char* createSym, const char* destroySym);
    ~ScopedModule() { if (ptr) destroy(ptr); if (lib) FreeLibrary(lib); }
};
```

- [ ] Write `ScopedModule<T>` or equivalent template helper in `shared/include/`
- [ ] Replace all seven sites in `editor/src/main.cpp`
- [ ] Replace sites in `sandbox/src/main.cpp` and test fixtures

#### 2b. Refactor `main()` into an `EditorApp` struct
`editor/src/main.cpp` is a single 347-line function with no internal structure — module loading, window creation, ImGui/D3D12 descriptor-heap plumbing, and the main loop all in one place. This is the natural point to extract a small `EditorApp` struct before the next feature phase adds real rendering on top of it and turns 347 lines into 700.

```cpp
struct EditorApp {
    bool LoadModules();
    bool InitGraphics();
    void RunLoop();
    void Shutdown();
};
```

- [ ] Extract `EditorApp` with the four methods above
- [ ] Move module handles and pointers into member variables
- [ ] Keep `main()` as a 5-line entry point

#### 2c. Add D3D12 barrier and per-frame allocator helpers in the renderer
`BeginFrame`, `BeginOffscreen`, `EndOffscreen`, and `EndFrame` each hand-build a `D3D12_RESOURCE_BARRIER` with the same five-field initialisation, differing only in resource/states. `CreateCommandAllocatorAndList` copy-pastes the same allocator-creation loop three times. Neither is wrong at current scale, but each new render pass will copy this pattern, and a wrong `StateBefore`/`StateAfter` typo turns into a validation-layer crash.

- [ ] Add a `TransitionBarrier(list, resource, before, after)` helper inside `d3d12_renderer.cpp`
- [ ] Add a `CreatePerFrameAllocators(count, outAllocators, outList)` helper to replace the three identical loops in `CreateCommandAllocatorAndList`

---

### Priority 3 — Gap closing

#### 3a. Give `game.dll` a way to reach the engine (`GameContext`)
`IGameModule` only exposes `Init()`, `Update(float)`, `SaveState`, `LoadState`. Gameplay code has no way to create entities, spawn physics bodies, or play sounds — `GameModule::Update` can only mutate its own private `GameState`. The hot-reload plumbing is fully built, but there's nothing for it to usefully reload because gameplay is sealed off from the systems it would need to drive.

```cpp
// shared/include/game_context.hpp
struct GameContext {
    IScene*   scene   = nullptr;
    IPhysics* physics = nullptr;
    IAudio*   audio   = nullptr;
};

// IGameModule updated
struct IGameModule : IModule {
    virtual bool Init(const GameContext& ctx) = 0;
    virtual void Update(float dt) = 0;
    virtual void SaveState(StateBlob& blob) = 0;
    virtual void LoadState(const StateBlob& blob) = 0;
};
```

- [ ] Add `shared/include/game_context.hpp` with the `GameContext` POD struct
- [ ] Update `IGameModule::Init` to accept `const GameContext&`
- [ ] Pass the context from `IScripting::LoadGame` (scripting module holds the pointers)
- [ ] Update `game.dll` to use the context in `Update` — at minimum, move the physics box via `IScene` to prove the wiring works
- [ ] Update `test_scripting.cpp` to pass a dummy context

#### 3b. Add a frame-time panel to the editor
The fence fix (2a from the previous backlog) removed the GPU stall but added no instrumentation — there is currently no way to answer "did that change make things faster?" A rolling frame-time display is the prerequisite for knowing whether the "real geometry" milestone regresses frame pacing.

- [ ] Add a ring buffer of the last 120 CPU frame-time deltas (the `QueryPerformanceCounter` delta already computed in the main loop)
- [ ] Add a D3D12 timestamp query pair (start/end of `ExecuteCommandLists`) for GPU time
- [ ] Render both as an `ImGui::PlotLines` in a small "Performance" panel in `EditorUI`

#### 3c. Wire `EventBus` and the custom allocators into a real consumer
Neither `EventBus` nor `LinearAllocator`/`PoolAllocator` is referenced anywhere outside their own tests — they are well-built but have no production caller. Either wire one into a real subsystem or remove them to stop paying their maintenance cost.

Suggested minimal wiring:
- Use `LinearAllocator` as a per-frame scratch allocator in the renderer (reset at top of `BeginFrame`)
- Fire a scene-hierarchy-changed event via `EventBus` in `SceneManager::SetParent` and `DestroyEntity`, consumed by the editor's scene tree to trigger a redraw

- [ ] Make a conscious decision — wire in or remove
- [ ] If wiring in: add one integration test per consumer

---

### Priority 4 — Stability additions

#### 4a. Extend the physics regression baseline to a trajectory
The current baseline checks position after exactly 60 steps. A single-frame snapshot can miss slow numerical drift from solver-iteration or step-count changes.

- [ ] Capture positions at steps 60, 120, 300, and 600 (1s, 2s, 5s, 10s) in `test_physics_baseline.cpp`
- [ ] Check each checkpoint stays within tolerance

#### 4b. Add an integrated editor soak test
The existing soak tests each DLL in isolation. An integrated test that drives the full module-loading sequence with N thousand simulated frames would catch interaction bugs the isolated tests structurally can't.

- [ ] Add `test_integrated_soak.cpp` to `engine.soak` — load all modules, run 10,000 frames with fixed dt, tick physics/audio/scripting together, resize the offscreen target mid-run

#### 4c. Tighten the hot-reload race regression test
The scripting soak tests `LoadGame`/`Tick`/`UnloadGame` sequentially, not concurrently. It covers handle leaks but not the race that bug 2b lived in. The fix for 2b is correct on inspection, but the regression test for it is indirect.

- [ ] Add a concurrent hot-reload stress test: watcher thread live, main thread calling `ReloadGame()` in a loop, second thread calling `SetFileTime` to simulate file changes

#### 4d. Add a crash handler to the editor
`SetUnhandledExceptionFilter` + `MiniDumpWriteDump` writing a `.dmp` on crash. Currently a crash in the editor gives nothing to diagnose after the fact. Cheap to add; important before real content starts flowing through the asset pipeline.

- [ ] Add `editor/src/crash_handler.cpp` — install the filter in `main()` before any DLL loads
- [ ] Write `.dmp` to `%TEMP%/nox_crash_<timestamp>.dmp`

---

### Priority 5 — Long term

- **`PhysicsModule::Shutdown` global state** — the Jolt `Factory::sInstance` is not ref-counted, so `Init`→`Shutdown`→`Init` in the same process is not clean. Acceptable now, but revisit if a "restart simulation" editor feature is ever added.
- **Static analysis in CI** — once CI is running, add `clang-tidy` or MSVC `/analyze` as a non-blocking job to surface lifetime and narrowing-conversion bugs before they need a debugger.

---

## Phase 9 — Real Geometry in the Viewport

Every phase so far has only ever cleared the screen to a solid colour. The natural next milestone is submitting actual draw calls — a mesh visible in the viewport panel. Work through the Priority 1–3 fixes above before starting this phase; the `EditorApp` refactor in particular will make the renderer additions much cleaner to integrate.

**Goals:**
- Define a `Mesh` type in `shared/include/types.hpp` — vertex buffer, index buffer, vertex count
- Add `IRenderer::UploadMesh` and `IRenderer::DrawMesh` to `i_renderer.hpp`
- Implement in `d3d12_renderer.cpp` — vertex/index buffer upload via upload heap, root signature, pipeline state object, draw call inside `BeginOffscreen`/`EndOffscreen`
- Load a hardcoded triangle or cube from `main.cpp` on startup and submit it each frame
- Confirm it renders into the viewport panel via the offscreen render target
- Use the frame-time panel (Priority 3b) to confirm frame pacing is not regressed

**Milestone:** A static mesh is visible in the editor viewport. The scene tree shows its entity, the inspector shows its transform, and the physics box from Phase 8 visibly falls and lands on the floor.