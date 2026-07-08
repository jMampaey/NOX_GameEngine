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
9. [Fixes & Next Steps](#fixes--next-steps)

---

## Architecture Overview

The engine is split into discrete DLLs, each owning a well-defined responsibility. The host executable (`Editor.exe` or `Game.exe`) loads them at runtime via `LoadLibrary` and communicates with each module only through pure abstract C++ interfaces. Concrete implementations never leak across DLL boundaries.

```
Editor.exe
    │
    ├── engine.core.dll       (ECS, memory, events)
    ├── engine.renderer.dll   (RHI, draw calls, render passes)
    ├── engine.scene.dll      (transforms, spatial queries)
    ├── engine.physics.dll    (rigidbodies, collision)
    ├── engine.audio.dll      (mixer, 3D spatializer)
    ├── engine.scripting.dll  (hot-reload host)
    │
    ├── engine.platform.dll   (window, input, file I/O)
    └── game.dll              (gameplay code — hot-reloadable)
```

All pure abstract interface headers live in `/shared/include` and are shared across every module with no DLL of their own.

---

## Module Breakdown

| Module | Binary | Responsibilities |
|---|---|---|
| **engine.core** | `.dll` | ECS, custom memory allocators, event bus |
| **engine.renderer** | `.dll` | RHI abstraction, D3D12/Vulkan backends, render passes |
| **engine.scene** | `.dll` | Transform hierarchy, spatial queries, scene graph |
| **engine.physics** | `.dll` | Wraps PhysX or Jolt Physics |
| **engine.audio** | `.dll` | Audio mixer, 3D spatializer |
| **engine.scripting** | `.dll` | Hot-reload host for `game.dll` |
| **engine.platform** | `.dll` | Window creation, input, file I/O — wraps Win32 |
| **editor** | `.exe` | Viewport, panels, asset browser, undo/redo, scene tree |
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
│   └── test_audio.cpp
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
add_library(engine.interfaces INTERFACE)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/shared/include"
)

# Third party — all managed via vcpkg
find_package(EnTT   CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(imgui  CONFIG REQUIRED)

enable_testing()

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

add_library(engine.core SHARED)

target_sources(engine.core PRIVATE
        src/core_module.cpp
)

target_link_libraries(engine.core
        PUBLIC engine.core.objects
)

target_compile_definitions(engine.core PRIVATE ENGINE_CORE_EXPORTS)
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

```cmake
# tests/CMakeLists.txt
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
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
)

target_link_libraries(engine.tests PRIVATE
        engine.core.objects
        engine.scene.objects
        doctest::doctest
)

include(doctest)
doctest_discover_tests(engine.tests)
```

Run tests from CLion by selecting the `engine.tests` target, or from the terminal:

```bash
cmake --build --preset debug --target engine.tests
./build/Debug/bin/engine.tests.exe --duration=true
```

---

## Fixes & Next Steps

Phases 0–8 are complete. What follows is a prioritised backlog of bugs, gaps, and improvements identified by static code analysis of the current working tree. Work through these before adding new feature phases — several of them will become significantly harder to fix once more code is built on top of them.

---

### Priority 1 — Blockers (fix before anything else)

#### 1a. Put the project under git
Nothing here is safe to iterate on without version control. Every recommendation below — CI, bisecting a future bug, diffing regressions — depends on this existing first.

#### 1b. Fix the miniaudio backend (audio is dead on arrival)
`engine/audio/src/miniaudio_config.hpp:20` has `MA_ENABLE_ONLY_SPECIFIC_BACKENDS` **already active** but every specific backend below it is commented out. In miniaudio, that means the compiled backend list is empty and `ma_engine_init` fails on every machine. The test suite stays green because every audio test silently no-ops when `deviceAvailable` is false — so the suite is green while almost none of `test_audio.cpp`'s assertions ever execute.

- [ ] Delete line 20, or uncomment `MA_ENABLE_WASAPI` explicitly
- [ ] Verify the fix by actually hearing a sound in the running editor, not just by a passing test
- [ ] Re-run `engine.tests.exe --duration=true` and confirm the real test count (the design doc claimed 183; static analysis found ~156 `TEST_CASE` occurrences — the discrepancy is likely caused by this silent-skip pattern)

#### 1c. Wire physics and audio into the main loop
`engine.physics.dll` and `engine.audio.dll` are never `LoadLibrary`'d by `editor/src/main.cpp` — only by their own unit tests. Phase 8 is complete on paper, but there is currently no gravity, no collision, and no sound anywhere in the actual running editor.

- [ ] Load `engine.physics.dll` in `main.cpp`, call `Step(dt)` each frame, add a floor body and a falling body, sync transforms to the scene graph
- [ ] Load `engine.audio.dll` in `main.cpp`, call `Update()` each frame, play one sound on startup to confirm the device initialises
- [ ] Make an explicit decision about `engine.core.dll`: either give it a real `LoadLibrary` consumer in the editor, or formally retire the DLL export table and document that core is always linked as an OBJECT library

---

### Priority 2 — High (fix before adding real rendering work)

#### 2a. Per-frame GPU stall in `EndFrame()`
`d3d12_renderer.cpp` calls `WaitForGPU()` unconditionally every frame, immediately after `Present`. This blocks the CPU until the GPU finishes, so despite the double-buffered swap chain (`FRAME_COUNT = 2`) you get single-buffered throughput. It's invisible now because the only work submitted is a screen clear, but every feature added on top of this will inherit the frame-rate ceiling, and it gets more invasive to change the more code calls into the renderer.

- [ ] Switch to per-frame-in-flight fence tracking — store one fence value per back buffer index, wait on it lazily at the start of `BeginFrame()` only if that buffer's prior frame hasn't finished
- [ ] Add a rolling CPU frame-time display in an ImGui panel *before* making this change, so there's a measurable before/after

#### 2b. Data race in the hot-reload watcher thread
`scripting_module.cpp`: `m_lastWriteTime` (a `FILETIME`) is read by the watcher thread every 500 ms and written by `ReloadGame()` on the main thread with no lock, no atomic, and no memory fence. `m_reloadPending` is correctly `std::atomic<bool>` — the concurrency was clearly thought about, just not applied uniformly to every shared field. A torn read of `m_lastWriteTime` can cause spurious reloads or silently missed reloads.

- [ ] Make `m_lastWriteTime` updates fully owned by one thread — either guard with a `CRITICAL_SECTION`, or restructure so the watcher thread only reads `m_sourcePath` (set once before the thread starts) and uses the existing `exchange`-based handoff for everything else

---

### Priority 3 — Medium (clean up before the next feature phase)

#### 3a. Fix the `CMakeLists.txt` case-sensitivity bug
Root `CMakeLists.txt` references `"${CMAKE_SOURCE_DIR}/Shared/include"` (capital S). The actual directory is `shared/include`. This works today because NTFS is case-insensitive, but will break on Linux CI, WSL, or a case-sensitive macOS volume.

- [ ] Change `Shared/include` → `shared/include` in the root `CMakeLists.txt`

#### 3b. Resolve the `IModule::Init()` override pattern
`IRenderer`, `IPhysics`, and `IAudio` each override `Init()` with a version that always returns `false`, to hide the base zero-arg `Init()` behind a parameterised one. This is an identical workaround repeated three times, and it allows calling code holding an `IModule*` to invoke the hidden `Init()` and get a silent failure instead of a compile error.

- [ ] Consider dropping `Init()` from `IModule` entirely and letting each module define its own typed init method — eliminates the mismatch rather than papering over it per-module

#### 3c. `engine.core` doesn't follow the "one factory per DLL" rule
`core_module.cpp` exports ~17 flat C functions rather than a single interface-returning factory. There is no `ICore` in `shared/include`. This is a mismatch between the stated architecture rule and what was actually built — and the export table has zero callers in the codebase anyway (tests link `engine.core.objects` directly).

- [ ] Either: introduce `ICore` and consolidate the exports behind it, or formally document that `engine.core` is always linked as an OBJECT library and remove the dead export table from `core_module.cpp`

---

### Priority 4 — Low (cheap to fix now, annoying later)

#### 4a. Dead code in `SceneManager::DestroyEntity`
`scene_manager.cpp:27-29`: an empty-lambda `View<SceneNodeComponent>` call sits directly above the `Raw()`-based loop that actually does the work. It's an abandoned first attempt that should be deleted.

#### 4b. Two spellings of "no parent"
`scene_manager.hpp` defaults `parent` to `entt::null`; `scene_manager.cpp` assigns `INVALID_ENTITY` in `CreateEntity`. Both evaluate to the same bit pattern today, but `INVALID_ENTITY` exists precisely to avoid depending on EnTT internals. Consolidate to `INVALID_ENTITY` everywhere.

#### 4c. ODR violation in `test_registry.cpp`
`test_registry.cpp` declares a global `struct TransformComponent { float x, y, z; }` — a different definition of the same name as `TransformComponent` in `scene_manager.hpp`, which is also compiled into `engine.tests` via `engine.scene.objects`. Two definitions of the same class name in one binary is undefined behaviour under the ODR.

- [ ] Wrap test-only components in an anonymous namespace, or rename them (`TestTransformComponent`)

#### 4d. `tests/CMakeLists.txt` adds sources two different ways
`add_executable(engine.tests test_physics.cpp test_audio.cpp)` followed by a separate `target_sources(engine.tests PRIVATE main.cpp ...)` for the rest. Consolidate to one `target_sources` call to match every other module's CMakeLists.

#### 4e. Minor renderer inconsistencies
- `CreateDXGIFactory2` is called separately in both `CreateDevice()` and `CreateSwapChain()` — create it once and reuse
- `Resize()` doesn't check the `HRESULT` of `ResizeBuffers`/`GetBuffer`; `CreateRTVHeap()` doing the same kind of calls does check — make error handling consistent

---

### Priority 5 — Stability tooling (before the next feature phase)

These aren't bugs, but they're what keeps bugs from hiding indefinitely as the codebase grows.

1. **CI that runs the test suite.** Add a `.github/workflows` job that runs `cmake --preset debug && cmake --build --preset debug && ctest` on every push. "N tests passing" should be a machine-verified fact, not a hand-maintained claim in this doc.

2. **DLL load/unload soak test.** Loop `Create*()`/`Destroy*()` 100–1000× for each module and watch process handle count and working set for growth. This is the highest-value new test for this architecture — DLL-boundary lifetime bugs (leaked COM objects, Jolt bodies never removed, `ma_sound` never uninitialised) won't be caught by a "create one, assert, destroy one" unit test but will show up in an editor session running for hours.

3. **Hot-reload stress test.** Call `ReloadGame()` in a tight loop while the file watcher thread is live, to exercise the race in bug 2b and to confirm `DeleteFileA` on temp DLL files doesn't silently fail and accumulate orphans.

4. **Warnings-as-errors.** No `CMakeLists.txt` currently sets a warning level. Add `/W4` to all targets; work toward `/WX`. The float/double and signed/unsigned conversions in the renderer and physics code are exactly what `/W4` surfaces for free.

5. **ASan on the allocator tests.** MSVC's `/fsanitize=address` on `test_linear_allocator.cpp` and `test_pool_allocator.cpp` directly validates the hand-written pointer arithmetic over `VirtualAlloc`'d memory — there is currently no sanitizer coverage at all.

6. **Physics regression baseline.** Capture Jolt body positions at a fixed step count and commit them as a golden baseline. This catches accidental behaviour changes from tuning step count, job count, or body limits — the kind of change that's easy to make for an unrelated reason and hard to notice broke simulation output.

---

### Next feature phase — Real geometry in the viewport

Once the above is addressed, the natural next milestone is submitting actual draw calls. Every phase so far has only ever cleared the screen to a solid colour. This will also be the first real stress test of the renderer's frame-pacing (after fixing 2a) and offscreen-target handling under real workload.