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
14. [Phase 13 — Asset Database & UUIDs](#phase-13--asset-database--uuids)
15. [Phase 14 — Scene Serialization & Play Mode](#phase-14--scene-serialization--play-mode)
16. [Phase 15 — Scene View Tools ✅](#phase-15--scene-view-tools-)
17. [Roadmap](#roadmap)
18. [Phase 16 — Static Analysis in CI](#phase-16--static-analysis-in-ci)
19. [Phase 17 — Component System & Reflection ✅](#phase-17--component-system--reflection-)
20. [Phase 18 — Content Browser](#phase-18--content-browser)
21. [Editor UI — Theme & Notifications](#editor-ui--theme--notifications)
22. [Asset Pipeline Architecture](#asset-pipeline-architecture)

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
    ├── engine.debugdraw.dll  (collider overlays, immediate-mode debug shapes — optional)
    │
    ├── engine.platform.dll   (window, input, file I/O)
    └── game.dll              (gameplay code — hot-reloadable)
```

> **Note:** `engine.core` (ECS, allocators, event bus) is intentionally **not** a DLL. Its primitives are low-level enough that a DLL boundary adds overhead with no benefit — `engine.core.objects` is always linked as an OBJECT library directly into targets that need it.

All pure abstract interface headers live in `/shared/include` and are shared across every module with no DLL of their own.

**Logging** is cross-cutting rather than a module. `shared/include/log.hpp` is header-only (`Log::Debug/Info/Warning/Error` with `std::format` syntax), so every module — including hot-reloaded `game.dll` — can use it without a link dependency. It writes tagged lines (`[INFO] `, `[WARN] `, …) to stdout. In the editor, `LogCapture` tees stdout/stderr into a queue that the Console panel drains every frame and uses the tag to set each line's level; untagged `printf` output falls back to keyword classification.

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
| **engine.debugdraw** | `.dll` | Physics collider overlay (via `IPhysics::GetDebugBodies`) and an immediate-mode debug-shape API (lines, boxes, spheres, capsules, labels, timed shapes) drawn through `IRenderer::DrawDebugLines`. Optional — the editor and game run without it |
| **engine.platform** | `.dll` | Window creation, input, file I/O — wraps Win32 |
| **editor** | `.exe` | Viewport, dockable panels (Scene Tree, Inspector, Materials, Assets, Console, Performance), asset watcher, log capture |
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
│   └── include/                # Headers shared across DLLs — interfaces + header-only utilities
│       ├── i_module.hpp
│       ├── i_platform.hpp
│       ├── i_renderer.hpp
│       ├── i_scene.hpp
│       ├── i_physics.hpp
│       ├── i_audio.hpp
│       ├── i_game_module.hpp
│       ├── i_scripting.hpp
│       ├── i_debug_draw.hpp        # IDebugDraw, DebugDrawSettings, DebugDrawOptions
│       ├── reflection.hpp          # Phase 17: ComponentInfo, FieldInfo, NOX_COMPONENT / NOX_META
│       ├── component_registry.hpp  # ComponentRegistry, RegisterAllComponents
│       ├── component_layout.hpp    # DropMismatchedComponentTypes (reload safety net)
│       ├── game_context.hpp        # POD of interface pointers passed to IGameModule::Init
│       ├── module_loader.hpp       # ScopedModule<T> RAII DLL loader
│       ├── log.hpp                 # Header-only leveled logging (Log::Info, …)
│       ├── math.hpp
│       ├── camera_math.hpp
│       ├── types.hpp               # EntityId, Vec3, Mat4, Vertex, MeshHandle, …
│       ├── event_bus.hpp
│       ├── event_queue.hpp
│       ├── event_payload.hpp
│       ├── file_utils.hpp
│       ├── asset_id.hpp            # UUID-based AssetID
│       ├── asset_meta.hpp          # .meta sidecar files
│       ├── asset_events.hpp
│       ├── nox_mesh.hpp            # Cooked binary formats
│       ├── nox_tex.hpp
│       ├── nox_scene.hpp
│       ├── resource_registry.hpp   # ResourceRegistry<K, Traits> template
│       ├── mesh_registry.hpp       # using MeshRegistry = ResourceRegistry<AssetID, MeshTraits>
│       ├── texture_registry.hpp    # using TextureRegistry = ResourceRegistry<AssetID, TextureTraits>
│       ├── material_registry.hpp
│       ├── mesh_loader.hpp
│       ├── texture_loader.hpp
│       ├── render_system.hpp
│       ├── physics_sync.hpp
│       ├── scene_assets.hpp
│       └── scene_serializer.hpp    # JSON scene save/load
│
├── engine/
│   ├── core/
│   │   ├── CMakeLists.txt
│   │   └── src/
│   │       ├── assets/             # asset_id.cpp
│   │       ├── ecs/                # registry.cpp/.hpp
│   │       ├── events/             # event_bus.cpp
│   │       ├── io/                 # file_utils.cpp
│   │       ├── memory/             # linear_allocator, pool_allocator
│   │       ├── resources/          # mesh/texture/material registries + loaders
│   │       └── systems/            # render_system, physics_sync, scene_assets, scene_serializer
│   ├── renderer/
│   │   └── src/
│   │       ├── d3d12_renderer.cpp/.hpp   # Multi-view (RenderView, MAX_VIEWS = 4)
│   │       └── shaders/
│   │           └── mesh_shader.hlsl
│   ├── scene/
│   │   ├── CMakeLists.txt          # generates the include-every-component .cpp
│   │   └── src/
│   │       ├── scene_manager.cpp/.hpp
│   │       ├── native_component.hpp      # native table, NOX_ENGINE_COMPONENT
│   │       └── components/               # one header per engine component (nox.*)
│   │           ├── transform.hpp, mesh.hpp, material.hpp
│   │           └── rigidbody.hpp, camera.hpp, debug_showcase.hpp
│   ├── physics/
│   │   └── src/physics_module.cpp/.hpp, jolt_config.hpp
│   ├── audio/
│   │   └── src/audio_module.cpp/.hpp, miniaudio_config.hpp
│   ├── scripting/
│   │   └── src/scripting_module.cpp/.hpp   # game.dll hot-reload (stage → swap)
│   ├── debugdraw/
│   │   └── src/debug_draw_module.cpp/.hpp
│   └── platform/
│       └── src/
│           └── win32_platform.cpp
│
├── editor/
│   ├── CMakeLists.txt
│   └── src/
│       ├── main.cpp                    # EditorApp — owns module lifetime, main loop
│       ├── editor_camera.cpp/.hpp      # Free-fly WASD+mouse camera
│       ├── editor_ui.cpp/.hpp          # Dockspace, Window/Debug menus, panel loop
│       ├── editor_theme.cpp/.hpp       # Fonts, colours, metrics, DPI scale
│       ├── notifications.cpp/.hpp      # Toasts in the bottom-right corner
│       ├── asset_watcher.cpp/.hpp      # Background cook + hot-reload events
│       ├── asset_database.cpp/.hpp     # AssetID ↔ path lookup for the editor
│       ├── asset_reloader.cpp/.hpp     # Applies hot-reload events to live registries
│       ├── log_capture.cpp/.hpp        # Tees stdout/stderr into the Console panel
│       ├── crash_handler.cpp/.hpp
│       ├── mouse_capture.cpp/.hpp
│       ├── picking.cpp/.hpp            # Ray-vs-AABB entity picking
│       ├── scene_gizmo.cpp/.hpp        # ImGuizmo wrapper (left-handed view fix)
│       ├── selection_outline.cpp/.hpp  # Mask + edge selection outline
│       ├── play_controller.cpp/.hpp    # Play/Stop via serializer snapshot
│       ├── scene_document.cpp/.hpp     # Open scene file, dirty state, save/load
│       ├── scene_edit.cpp/.hpp         # Editor-side scene mutations
│       ├── component_edit.cpp/.hpp     # Inspector edit logic: Add Component list, validated Commit
│       ├── component_extensions.cpp/.hpp # Per-component editor hooks (required, onEdited, drawAfter, …)
│       ├── debug_showcase.cpp/.hpp     # Debug-draw showcase scene
│       └── panels/
│           ├── i_panel.hpp                 # Base class: name, open flag, Tick/Draw
│           ├── panel_utils.hpp             # Shared ImGui helpers (tint pack/unpack, FileName)
│           ├── scene_tree_panel.cpp/.hpp
│           ├── inspector_panel.cpp/.hpp    # Transform + per-entity material/tint
│           ├── materials_panel.cpp/.hpp    # Shared material library (closed by default)
│           ├── scene_view_panel.cpp/.hpp   # Editor camera view (was viewport_panel)
│           ├── game_view_panel.cpp/.hpp    # Game camera view
│           ├── play_toolbar.hpp
│           ├── performance_panel.cpp/.hpp
│           ├── assets_panel.cpp/.hpp
│           └── console_panel.cpp/.hpp
│
├── game/
│   ├── CMakeLists.txt
│   └── src/
│       ├── game_module.cpp/.hpp
│       └── components/             # one header per game component (game.*), compiled automatically
│           └── health.hpp
│
├── tools/
│   └── cooker/
│       ├── CMakeLists.txt          # engine.cooker.objects OBJECT lib + engine.cooker CLI
│       └── src/
│           ├── main.cpp
│           ├── cooker.cpp/.hpp
│           ├── asset_scanner.cpp/.hpp  # UUID assignment, duplicate resolution
│           ├── asset_meta.cpp
│           ├── obj_parser.cpp/.hpp
│           └── stb_impl.cpp
│
├── sandbox/                    # ⚠️ DROPPED — removed from the build in `0b795ac`; files still on
│   ├── CMakeLists.txt          #   disk untracked. Not migrated — physically delete when cleaning up.
│   └── src/
│       └── main.cpp
│
├── tests/                      # grouped by what they test (2026-09-28)
│   ├── CMakeLists.txt
│   ├── main.cpp                # doctest entry point, shared by all three targets
│   ├── support/                # shared helpers — headers only
│   │   ├── stub_renderer.hpp   #   RecordingRenderer: the one IRenderer fake
│   │   ├── cooked_files.hpp    #   write minimal cooked files for registry tests
│   │   ├── test_files.hpp
│   │   ├── test_file_io.hpp
│   │   └── test_paths.hpp
│   ├── core/                   # allocators, ECS registry, events, math, log, file utils, reflection
│   ├── modules/                # renderer, scene, scripting, physics (+ baseline), audio
│   ├── resources/              # loaders; mesh / texture / material / resource registries
│   ├── assets/                 # OBJ import + handedness, winding, cooker, cooked formats,
│   │                           #   AssetID, .meta, scanner, watcher
│   ├── systems/                # serializer, render system, physics sync, asset reloader,
│   │                           #   play controller, scene document, scene edit,
│   │                           #   picking, selection outline
│   └── soak/                   # engine.soak: DLL lifetime, integrated, hot-reload race,
│                               #   asset identity, scene
│
├── documentation/
│   ├── engine_design.md
│   ├── command_cheat_sheet.md
│   └── code_analysis_*.md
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
# add_subdirectory(sandbox)    ← removed in `0b795ac`; sandbox was dropped, not migrated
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
# tests/CMakeLists.txt (abbreviated — the real file lists every source)
add_executable(engine.tests)
target_sources(engine.tests PRIVATE
        main.cpp
        core/test_linear_allocator.cpp      # … one line per test file, grouped
        modules/test_scene.cpp              #     by folder with a comment each
        resources/test_mesh_registry.cpp
        assets/test_asset_scanner.cpp
        systems/test_scene_serializer.cpp
        # editor sources under test
        "${CMAKE_SOURCE_DIR}/editor/src/asset_watcher.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/play_controller.cpp"
)
target_include_directories(engine.tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"       # #include "support/stub_renderer.hpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        "${CMAKE_SOURCE_DIR}/editor/src")
target_link_libraries(engine.tests PRIVATE
        engine.core.objects engine.scene.objects engine.cooker.objects engine.systems.objects
        doctest::doctest psapi)

add_executable(engine.soak)
target_sources(engine.soak PRIVATE main.cpp soak/test_soak.cpp soak/test_integrated_soak.cpp
        soak/test_hotreload_race.cpp soak/test_asset_soak.cpp soak/test_scene_soak.cpp
        # + the editor sources the asset and scene soaks drive)
        target_link_libraries(engine.soak PRIVATE
        engine.core.objects engine.scene.objects engine.cooker.objects engine.systems.objects
        doctest::doctest psapi)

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

**Milestone:** Physics simulation running with Jolt, 3D audio via miniaudio. ✅ *(Test count as of Phase 8: 158 in `engine.tests`, 166 total. Current count after Phase 17, 2026-10-05: 635 in `engine.tests` + 19 in `engine.soak` = 654 total.)*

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

Sixth code analysis run on 2026-09-25 at commit `4692a50` (14 commits, +3,147/−991 lines across 55 files since `fa5d8f5`). This cycle added `engine.debugdraw.dll`, leveled logging (`Log` / `LogCapture` / Console panel) and `IPhysics` debug readback (`GetDebugBodies`, `DebugBodyInfo`, `MotionType`). The review's findings and their fixes are recorded directly below; older items follow unchanged, with open ones carried forward. Earlier history: fifth review 2026-09-18 at `fa5d8f5`, fourth review 2026-07-13.

Test count after these fixes: 286 in `engine.tests` + 14 in `engine.soak` = 300 total. *(Current count: see the Phase 8 milestone line — 654 total after Phase 17.)*

---

### 2026-09-25 review fixes ✅

All done before starting Phase 13. Every item compiles, `engine.tests` passes, and each was verified in the editor.

- [x] **W1 — Phase 12 material rendering had regressed.** `game_module.cpp` and `inspector_panel.cpp` had both rolled back to their Phase 11 versions (the headers and every engine-side Phase 12 piece survived, so it compiled and every test passed). Restored: `GameModule::Init` creates the `Checker` and `Grid` materials and assigns them; `Update` draws through `ResolveEntityMaterial` (`MaterialRegistry::Resolve` + `CombineTint`); `Shutdown` destroys only the materials it created. The review's claim that the inspector picker "still exists" was wrong — it had to be rewritten too.
  - *Temporary:* `TextureRegistry::FlushPending` gives a hot-reloaded texture a **new** handle, so a `MaterialAsset` holding the old one would render white. `GameModule::SyncMaterialTextures` patches every material still pointing at an old handle. Removed in Phase 14, when `MaterialAsset` stores an `AssetID`.
  - *Fixed later (2026-09-27):* the first version remapped one texture at a time. Because the renderer **reuses freed slots**, one texture's new handle can equal another's old handle (seen in practice: grid's new handle was checkerboard's old one), so a sequential remap could move a material twice. It now collects every change first and applies them in one pass against the old handles. Lesson for Phase 14: a stored GPU handle is unsafe as soon as slots are reused.
  - *Lesson:* nothing tests the `game.dll` draw path, which is why the regression was invisible. Phase 14's recording `IRenderer` fake (`test_render_system.cpp`) closes that gap.
- [x] **W2 — Dead `DrawDebugBox` removed** from `IRenderer`, `D3D12Renderer` and the three `StubRenderer`s (`test_mesh_registry.cpp`, `test_mesh_loader.cpp`, `test_cooker.cpp`), along with its leftover `printf` counter and the unit-cube VB/IB it alone used. `m_debugPSO` (depth off) stays — `DrawDebugLines(..., depthTest = false)` uses it. Third time all stubs needed the same edit; merge them into one shared stub when Phase 14 adds the recording fake.
- [x] **Shader compile flags** — one `kShaderCompileFlags` constant at the top of `d3d12_renderer.cpp`, used by all four `D3DCompile*` calls: `D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION` under `_DEBUG`, `D3DCOMPILE_OPTIMIZATION_LEVEL3` otherwise. Previously the mesh shader was always unoptimised and the debug-line shader never had debug info. Closes the long-standing Housekeeping item (flags part only — see below).
- [x] **W3 — Job-system thread count** (`physics_module.cpp`, `PhysicsModule::Init`): `hardwareThreads == 0 ? 1 : hardwareThreads - 1`. The review's suggested `std::max(1u, hardware_concurrency() - 1)` would not have worked: the unsigned `0u - 1` wraps to `UINT_MAX` before `max` runs.
- [x] **W4 — Degree/radian constants**: the four local copies in `physics_module.cpp` replaced with `Math::TO_RAD` / `Math::TO_DEG`. Verified bit-identical as `float`, so the physics baseline is unaffected.
- [x] **Startup cook order** *(found while verifying a fresh Release build)*: `game.dll` was loaded before `ui.Init`, which is where `AssetWatcher::Init` synchronously cooks missing assets. On a fresh build directory every asset failed to load, and because registries don't retry failed loads the scene stayed empty for the whole session. `LoadGame` now runs at the end of `InitGraphics`, after `ui.Init` (commented in `main.cpp`). The underlying "no retry" weakness is scheduled in Phase 13 Step 4.
- [x] **Documentation drift** — `engine.debugdraw`, logging, the editor panels and the test list/count added to this document.

**Editor changes made alongside the fixes:**
- [x] **Debug → Show Debug Drawing** (2026-09-28): a master switch (`DebugDrawSettings::enabled`) above the per-category toggles. Off hides the physics overlay, custom shapes and labels; the category toggles are greyed out but keep their state, and queued timed shapes keep ageing so they still expire on schedule.
- [x] **Source assets live in `game/assets/`** (2026-09-28), not `editor/assets/`: they are the game's content. The runtime only ever reads cooked files (`bin/assets/<uuid>.*`), so a future standalone game executable needs a build step that cooks `game/assets` into its `bin/assets` (`engine.cooker.exe --all`). The editor's `POST_BUILD` copy of the source folder into `bin/editor/assets` was removed — nothing read it. All assets kept their UUIDs through the move, because the `.meta` files moved with them.
- [x] **Materials panel** — the shared material library moved out of the Inspector into `MaterialsPanel` (create, rename, texture, base tint, delete). Closed by default; docked as a tab next to Assets. The Inspector keeps the per-entity material picker and tint override.
- [x] **All panels can be closed and reopened** — `IPanel` is now a small base class owning the panel's name and open flag. Every panel calls `ImGui::Begin(GetName(), OpenFlag())`; the Window menu is generated from the panel list; `EditorUI` calls `Draw()` only on open panels and a new `Tick()` on every panel every frame (the Console drains `LogCapture` there so nothing is lost while it's closed). The dockspace layout uses `GetName()` so each title is defined once. `IPanel` now holds state, so a rename to `EditorPanel` would suit the `I` prefix convention better.
- [x] **`panel_utils.hpp`** — header-only, editor-private ImGui helpers shared by the Inspector and Materials panel (`UnpackTint` / `PackTint` using ImGui's rounding converters, `FileName`).
- [x] ImGui ID conflict in the Inspector: the "Material" header and combo shared a label; the combo is now `"Material##picker"`.

**Found while verifying the fixes (2026-09-27):**
- [x] **Asset hot-reload never worked since the queue-and-drain change.** `EditorUI::m_eventBus` was never assigned, and `EventQueue::FlushTo` silently discards events when the bus is null, so no `AssetUpdatedEvent` ever reached a registry. `EditorUI::Init` now stores the bus and warns when the watcher can't start. `AssetWatcher::Init` ignoring its `eventBus` parameter is what made the mistake easy — Phase 13 Step 3b removes that parameter.
- [x] **Textures rendered mirrored.** `cube.obj` / `floor.obj` were authored with left-handed UVs (and the floor also wound against its normal). The assets were corrected, and the OBJ importer now detects handedness itself: an area-weighted vote over every triangle's UV frame (U × V against the normal). Winding-vs-normal can't detect handedness, because a mirror flips positions and normals together. A left-handed file is converted by negating Z and reversing every triangle; any triangle still wound against its normals gets the old per-triangle fix and a warning. `ObjParser::Parse(path, ObjHandedness)` can force a convention (the hook for a future `.meta` import setting). Tests: `test_obj_handedness.cpp` uses the original files as fixtures and checks they cook to the same mesh as the corrected ones.

**Carried from the review, not done here:**
- [ ] **Static analysis in CI** — still the top stability item (Priority 5). → Scheduled as [Phase 16](#phase-16--static-analysis-in-ci).
- [ ] **Debug-draw render regression test** — e.g. `DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, and depth vs. no-depth PSO selection. Fits naturally with Phase 14's recording `IRenderer` fake.
- [ ] **Per-pass GPU timing for the debug-draw pass** — not urgent at the current scene size.
- `ResourceRegistry<K,V>`, the cooker OBJECT library → Phase 13 Step 0. `GameContext` ownership comment → Phase 14.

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

- [x] Replace the single `memcpy` with a per-row copy loop (`d3d12_renderer.cpp:990-995`): `mappedBytes + row * alignedPitch`, where `alignedPitch = (rowPitch + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1)`; footprint `RowPitch` updated to `alignedPitch` (`:1014`)
- [x] Regression test added to `test_integrated_soak.cpp` — "UploadTexture with non-64-pixel-wide texture returns valid handle (F9 regression)": uploads a 100×100 checkerboard (raw pitch 400 B, aligned to 512 B), asserts `tex != INVALID_TEXTURE`, runs one well-formed frame. With the debug layer unconditionally on, the broken single-`memcpy` path also fires a D3D12 validation error at `CopyTextureRegion`.

#### F10. Fix EventBus thread safety *(engine.core)*
The `AssetWatcher` background thread now calls `EventBus::Publish` while the main thread calls `Subscribe`/`Unsubscribe` during game reload. There is no synchronization. This is a live data race.

- [x] **Decide the threading contract** first: either (a) add an SRWLOCK inside `EventBus` so Publish/Subscribe/Unsubscribe are individually atomic, or (b) have the background thread enqueue events into a lock-free ring buffer and drain them on the main thread at the top of the frame
- [x] Document the chosen contract as a comment on `EventBus` (and in `event_bus.hpp`)
- [x] After deciding, write the concurrent hot-reload stress test (4c below) against the new contract

#### F11. Delete the stale `event_bus.hpp` duplicate *(engine.core)*
A stale copy of `event_bus.hpp` lives in `engine/core/src/events/` while the canonical one is in `shared/include/`. Any file including via the long `../../../../` relative path silently diverges when either copy is edited.

> ⚠️ **Phantom-fixed** — `ee08cbc` removed the file from git tracking (`git rm`) but it is still physically on disk. As of the 2026-09-18 review it has actively diverged: the untracked copy is missing the entire F10 threading-contract comment block. It sits on the same include path and looks identical to tracked files in most editors — anyone editing the wrong copy reintroduces the original bug silently.

- [x] Normalize all `#include` paths to `"event_bus.hpp"` (resolved via `target_include_directories`)
- [ ] Physically delete `engine/core/src/events/event_bus.hpp` from disk (not just from git's index)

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
- [ ] ~~Migrate `sandbox/src/main.cpp` to `ScopedModule`~~ — sandbox was **dropped** from the build (`0b795ac`); `sandbox/CMakeLists.txt` and `sandbox/src/main.cpp` are still on disk untracked. Physically delete from disk to finish the cleanup.
- [x] Remove the debug `printf` block in `EditorCamera::Update` (Space key path) — it spams the console during normal editing
- [x] `#ifdef` the shader debug flags behind `_DEBUG` — done 2026-09-25 (`kShaderCompileFlags` in `d3d12_renderer.cpp`)
- [ ] Load `mesh_shader.hlsl` from a DLL-relative or compile-definition path instead of the CWD-relative `L"mesh_shader.hlsl"` (split out of the item above; still open)

  > ⚠️ **Never done** — marked `[x]` since before the 07-13 review. `git blame` confirms `d3d12_renderer.cpp:691` (`D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION`, unconditional) and `:693` (CWD-relative `L"mesh_shader.hlsl"`) both trace to 2026-07-09/10 and have never been touched. A good candidate to pair with the `NOX_ASSET_SOURCE_DIR`-style compile-definition pattern already used in `editor/CMakeLists.txt`.
- [x] Delete the empty `target_compile_definitions` stub in `tests/CMakeLists.txt` (has a "remove after capturing" comment; the capture was done)
- [x] Fix `UploadMesh` partial-failure leak — if the index-buffer upload fails after the vertex buffer succeeded, add `mesh = {}` on the failure path

*New items from 2026-07-13 review:*
- [x] Fix the shader normal transform — `mesh_shader.hlsl` now receives `gNormalMat` (inverse-transpose of world's upper 3×3) as 12 root constants (DWORDs 48-59 of slot 0); `DrawMesh` computes `Math::Transpose(Math::Inverse(worldMatrix))` per draw. Root signature slot 0 expanded from 48 → 60 DWORDs (total 62, under the 64-DWORD limit). Regression test in `test_math.cpp`: verifies diag(0.5,1,1) for a 2×-X-scale world and that a 45° normal is correctly tilted away from the stretched axis.

  > ~~⚠️ **Fix attempted but mathematically incorrect**~~ — Fixed. Column-normalization removed; `gNormalMat` is the correct inverse-transpose.
- [x] Fix `AssetWatcher::Init` return value — `editor_ui.cpp:30` ignores the return value; a watcher failure is silent
- [x] Fix `AssetWatcher::Shutdown` thread handle leak — `asset_watcher.cpp:57-58` closes the thread handle even on `WaitForSingleObject` timeout, leaving the thread running against a destroyed object
- [x] Show cooked textures in the Assets panel — `assets_panel.cpp:34` lists only `.noxmesh` files; cooked `.noxtex` assets are invisible in the panel that exists to show cooked assets
- [x] Remove unused `stb_impl.cpp` from the cooker's `CMakeLists.txt` — the cooker compiles it but never calls any `stb_image` function
- [x] Document the three run-from-`bin/` requirements (`game.dll`, `mesh_shader.hlsl`, `assets/`) in a comment or README section; derive paths from the module location once the engine matures
- [x] Update the Phase 8 milestone test count in this document — updated to 277 (`engine.tests`) + 13 (`engine.soak`) = 290 total as of 2026-09-18

*New items from 2026-09-18 review:*
- [x] Physically delete the two orphaned untracked files — `engine/core/src/events/event_bus.hpp` and `sandbox/` — from disk (confirmed gone by the 2026-09-25 review)
- [ ] *(→ Phase 13 Step 0)* Consolidate `mesh_registry.cpp` / `texture_registry.cpp` / `material_registry.cpp` into a `ResourceRegistry<Key, Value>` template — now justified by three near-identical instances (§4.5); a fourth asset type would make this unavoidable
- [x] *(→ Phase 14, closed in Phase 17 Step 2)* Resolve the `GameContext` ownership contradiction — `game_context.hpp:12` says "game.dll must never store the context beyond Init", while `game_module.hpp:33` stores `GameContext m_ctx` as a member and reads it throughout `Shutdown`/`Update`. Either update the comment or change the code; document why
- [ ] *(→ Phase 13 Step 0)* Extract cooker sources into an `engine.cooker.objects` OBJECT library — `obj_parser.cpp` and `cooker.cpp` are currently compiled directly into both `editor.exe` and `engine.cooker.exe`, the same pattern Priority-3b just fixed for `engine.core` resources

---

### Priority 5 — Long term

- **Static analysis in CI** *(→ [Phase 16](#phase-16--static-analysis-in-ci))* — add `clang-tidy` or MSVC `/analyze` as a non-blocking nightly job alongside the existing `engine.soak`/`engine.asan` job. The case is now stronger than ever: F2 (static-in-recursion) survived a phantom fix; F9's row-pitch revert appeared verbatim but went undetected for 23 commits; the shader-debug-flags checkbox has been wrong since 2026-07-09. None of these needed semantic understanding to catch — `/analyze` would very plausibly have flagged the row-pitch regression the day it landed.
- **`PhysicsModule::Shutdown` global state** — `Factory::sInstance` is not ref-counted; `Init`→`Shutdown`→`Init` in the same process is not clean. Fine now; revisit if a "restart simulation" feature is ever added.
- **Automate doc-vs-code cross-check** — three checkboxes have now been wrong across two reviews (F2, F9, shader-flags). A habit of citing a concrete `file:line` reference inside each checkbox — as the 2026-09-18 review does — makes the next verification mechanical rather than requiring a full re-read.

---

## Phase 12 — Material Registry & Per-Entity Assignment ✅

**Goals:**
- [x] Add `MaterialHandle` / `INVALID_MATERIAL` to `shared/include/types.hpp`
- [x] Add `Material` struct (`TextureHandle` + `uint32_t tint`) — replaces raw `TextureHandle` in `DrawMesh`
- [x] Implement `MaterialRegistry` in `engine/core/src/resources/material_registry.cpp` — handle/slot/occupied-flag pattern, keyed by handle rather than path; `Create`/`Destroy`/`Resolve` verbs; every public method null/invalid-checks consistently; `Shutdown()` documents why `m_nextHandle` is intentionally not reset
- [x] Add `CombineTint(uint32_t a, uint32_t b)` to `math.hpp` — standard fixed-point `×(b+1)>>8` byte-multiply per channel, correct for the RGBA8 packed-tint case
- [x] Add `MaterialRegistry` to `GameContext` and `EditorApp`; wire into the per-frame update path alongside mesh and texture registries
- [x] Inspector panel — per-entity material assignment (deferred from Phase 11); dropdowns for texture and tint colour per selected entity
- [x] Add `tests/test_material_registry.cpp` — 25 `TEST_CASE`s covering the full CRUD surface, including `Resolve` on destroyed handles and handle exhaustion
- [x] Add round-trip and override tests to `test_scene.cpp` and `test_math.cpp`

**Milestone:** ✅ Each entity in the scene can have an independently assigned material (texture + tint) editable in the inspector. The material registry follows the same handle/slot contract as mesh and texture registries. 277 unit tests in `engine.tests` + 13 in `engine.soak` = 290 total.

> **2026-09-25:** the `game.dll` draw path and inspector UI of this phase regressed during the debug-draw/logging cycle and were restored (see *2026-09-25 review fixes*). The material library now lives in its own Materials panel; the Inspector keeps per-entity assignment and tint.

---

## Phase 13 — Asset Database & UUIDs ✅

Every asset in the engine is currently identified by its file path. `game.dll` loads `"assets/cube.noxmesh"`, the registries are keyed by path, and `AssetUpdatedEvent` carries a `char path[256]`. That works until a file is renamed or moved: every reference to it breaks, and nothing can tell a moved asset apart from a deleted one plus an unrelated new one. Phase 14 is about to write asset references into scene files, so this is the last cheap moment to change what an asset reference *is*.

This phase gives every asset a permanent 128-bit UUID. The UUID lives in a `.meta` sidecar file next to the source asset and is committed to Git. Cooked files are named by UUID, the registries are keyed by UUID, and hot-reload events carry a UUID. Paths become display metadata only.

### Design decisions

**1. UUIDs are identity; handles stay the runtime index.** These do two different jobs, and the engine keeps both:

| | `AssetID` (UUID) | `MeshHandle` / `TextureHandle` |
|---|---|---|
| Lifetime | Forever — survives renames, moves, re-cooks, restarts | One process run; changes on every hot reload |
| Stored on disk | Yes — `.meta` files, cooked headers, scene files | Never |
| Used for | Referring to an asset | Indexing a GPU resource |
| Produced by | `.meta` file (generated once) | `IRenderer::UploadMesh` / `UploadTexture` |

The registry is the bridge: `Load(AssetID)` / `Get(AssetID)` → handle.

**2. `AssetID` is a 16-byte POD.** `struct AssetID { uint64_t hi, lo; }` is safe to pass across the DLL boundary (rule 1), cheap to compare (two integer compares, versus a `strcmp` over a 256-byte path), and the all-zero value is `INVALID_ASSET`. The text form is the standard lowercase `8-4-4-4-12` hex (`3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47`), used in `.meta` files, scene files and logs.

**3. Random version-4 UUIDs.** An `AssetID` is 128 random bits from a `thread_local std::mt19937_64` seeded by `std::random_device` (backed by the OS CSPRNG on MSVC). The four version bits are then set to `0100` and the two variant bits to `10`, which is what makes the value a valid RFC 9562 v4 UUID that other tools recognise. With 122 random bits, the chance of a collision among a million assets is around 10⁻²⁵. A 64-bit ID would also be safe at this scale, but the standard format costs nothing extra and plays well with external tooling.

**4. The UUID lives in a sidecar `.meta` file.** `cube.obj` gets `cube.obj.meta` in the same folder. This is essentially Unity's approach. The UUID must be attached to the *source* file, because that is the thing you rename and move, and a sidecar survives re-cooking. A single central database file was considered and rejected: every asset import touches the same file, which makes it a constant Git merge conflict, and it can silently fall out of sync with the folder. `.meta` files are small JSON documents (nlohmann-json, introduced in this phase and reused by Phase 14):

```json
{
  "uuid": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
  "type": "mesh",
  "metaVersion": 1
}
```

`type` is `"mesh"` or `"texture"`. Future importer settings (sRGB, mip generation, mesh scale) will go in this file too, which is another reason the sidecar is the right home.

**5. Cooked files are named by UUID and carry the UUID in their header.** The cooker writes `assets/<uuid>.noxmesh` and `assets/<uuid>.noxtex`. The runtime therefore never needs a path table: UUID → cooked file is a pure function (`MakeCookedPath`). Both headers gain an `AssetID` field, and the loaders check it against the requested ID, so a stray or mis-copied cooked file is rejected instead of silently loaded. The cost is that `assets/` is unreadable in Explorer; the Assets panel shows names instead.

**6. Moves and renames need no re-cook.** Because the cooked file name depends only on the UUID, moving `cube.obj` + `cube.obj.meta` into a subfolder changes nothing in `assets/`. The watcher only has to update its UUID → source-path table. This is the payoff that makes the whole phase worth it, and the milestone checks it explicitly.

**7. One writer for `.meta` files: the watcher thread.** At startup, before the watcher thread starts, `AssetDatabase::Scan` runs on the main thread. It walks the source tree, generates missing `.meta` files, and resolves duplicates. It then hands a snapshot of the UUID → path table to the watcher, which owns its private copy from then on and is the *only* code that creates or edits `.meta` files. The main-thread `AssetDatabase` mirrors changes through the existing queue-and-drain events. There is no shared mutable table and no lock, following the same model the watcher already uses for `AssetUpdatedEvent`. Editor-initiated renames in the Assets panel simply move both files on disk and let the watcher detect the move, so there is exactly one code path for moves.

*Implementation note (Step 3a):* the startup scan and the per-poll watcher logic are one class, `AssetScanner`, which compares the file system with the previous table and returns a list of changes. It never cooks or publishes; the database and the watcher each own an instance and a table, so the "one writer, no shared table" rule holds and both always classify changes identically.

**8. Explicit rules for the two classic failure cases.**
- **Duplicate UUID** (a source file copied together with its `.meta`): the file with the *newer creation time* keeps the source bytes but gets a freshly generated UUID. Creation time is used rather than write time because Windows preserves the last-write time on copy but sets a new creation time. A warning is logged either way.
- **Source moved without its `.meta`** (or `.meta` deleted): the watcher sees a source with no `.meta` and generates a new UUID. References to the old UUID break. This cannot be detected automatically, so the Assets panel is the supported way to rename and move files, and an orphaned `.meta` (a `.meta` with no source next to it) is reported as a warning so the user can put things back. Orphaned `.meta` files are never deleted automatically, because the user may be halfway through a manual move.

**9. Deleting a source keeps the cooked file until an explicit clean.** When a source disappears, the watcher emits `AssetRemovedEvent`. The registries keep the loaded resource, and the cooked file stays on disk. A "Clean Orphaned Cooked Files" action in the Assets panel deletes any `assets/<uuid>.*` whose UUID no longer has a `.meta`.

**Step 0 — Prerequisites (from Housekeeping)** ✅
- [x] Physically delete the orphaned `engine/core/src/events/event_bus.hpp` and `sandbox/` from disk (confirmed by the 2026-09-25 review)
- [x] Extract cooker sources into an `engine.cooker.objects` OBJECT library. The stb implementation moved into it as the only copy (`editor/src/stb_impl.cpp` deleted); `editor` and `engine.tests` link the library instead of compiling cooker sources themselves.
- [x] Consolidate the registries into `ResourceRegistry<Key, Traits>` (`shared/include/resource_registry.hpp`). **Deviation:** only `MeshRegistry` and `TextureRegistry` became aliases of the template. `MaterialRegistry` creates named assets in memory, is looked up by handle and has no loading or hot reload, so it stays its own class. Also:
  - The key is `ResourcePath` (normalised, case-insensitive; null / empty / too-long paths are invalid instead of silently truncated). Switching to `AssetID` means two overloads (`IsValidKey`, `DescribeKey`) plus the traits' `Load`.
  - **Failed loads are remembered and retried** (pulled forward from Step 4): the key stays registered with an invalid handle and loads on `MarkStale` + `FlushPending` or a repeated `Load`. `ForEach` skips entries that aren't loaded.
  - The old headers claimed `MarkStale` was safe from any thread; it never was (`Find` races with `Load`). The contract is now main thread only.
  - Tests: `test_resource_registry.cpp` (fake traits and context — the texture registry previously had no tests at all).

**Step 1 — `AssetID` type** ✅
- [x] `shared/include/asset_id.hpp`, included from `types.hpp`; implemented in `engine/core/src/assets/asset_id.cpp`. **Deviation:** `Generate`, `ToString` and `FromString` are members (`AssetID::Generate()`, `id.ToString(...)`, `AssetID::FromString(...)`) rather than global free functions, to avoid clashes with generic names; the struct is still a 16-byte POD (`static_assert`). `MakeCookedPath` stays a free function. The generator is seeded with eight `random_device` words through a `seed_seq`.
- [x] `tests/test_asset_id.cpp` — everything listed originally, plus a fixed sample checked against known `hi`/`lo` values (a round trip alone can't catch a bit-order mistake made the same way in both directions) and leading zeros in every group.

**Step 2 — `.meta` files and cooked formats** ✅
- [x] nlohmann-json in `vcpkg.json` and `find_package` in the root; linked `PRIVATE` to `engine.cooker.objects` only.
- [x] `shared/include/asset_meta.hpp` + `tools/cooker/src/asset_meta.cpp`. **Deviations:**
  - `ReadMeta` returns `MetaReadResult { Ok, NotFound, Malformed, UnsupportedVersion }` instead of `bool`. A meta from a newer engine must never be treated as broken and regenerated — that would give the asset a new UUID.
  - `MoveFileExA` (+ `MOVEFILE_WRITE_THROUGH`) instead of `MoveFileExW`: every path in the pipeline comes from the ANSI Win32 functions, so converting to UTF-16 could only introduce encoding mismatches.
  - Output is deterministic (`ordered_json`, fixed key order, 2-space indent), so re-writing an unchanged meta never shows up in Git. Unknown extra fields are ignored for forward compatibility.
  - `MakeMetaPath` added.
- [x] `AssetID id` at the **end** of `NoxMeshHeader` / `NoxTexHeader` (32 bytes each; `NOX_MESH_VERSION` 3, `NOX_TEX_VERSION` 2), so existing field offsets didn't move.
- [x] Loaders take the expected `AssetID` and reject a mismatch before uploading anything. *Transitional:* the parameter defaults to `INVALID_ASSET` (no check) until Step 3b.
- [x] `CookMesh` / `CookTexture` take `(src, id, dst)`. New in the cooker library: `AssetTypeFromSourcePath`, `ResolveSourceMeta` (read or create; never overwrites a malformed, newer-version or wrong-type meta), `CookSourceFile`, and `CookAll`, which resolves every meta *before* cooking so a duplicated UUID can't overwrite another asset's cooked file. Duplicates fail the batch but are never fixed by it (Decision 8 is the editor's job).
- [x] `engine.cooker.exe <source> <cookedDir>` and `--all <sourceRoot> <cookedDir>`; exceptions from `std::filesystem` are caught and reported.
- [ ] Update the CI pre-cook step to `--all` and delete the old path-named cooked files — moved to Step 3b, when the editor stops loading path-named files.
- [x] Tests: `test_asset_meta.cpp` (exact bytes written, 13 malformed variants, newer version) and `test_cooked_assets.cpp` (headers, loaders, old formats rejected, meta creation/reuse, `--all` on nested folders, duplicates).

**Step 3a — `AssetScanner` and `AssetDatabase`** (split from the original Step 3 so every delivery leaves a working editor)
- [ ] `tools/cooker/src/asset_scanner.cpp/.hpp` (in `engine.cooker.objects`) — `AssetScanner::Scan(AssetTable&)` compares the source tree with the previous table and returns `AssetChange`s (`Added`, `Moved`, `Modified`, `Removed`, each with `needsCook`) plus warnings. It writes `.meta` files where the rules say so but never cooks or publishes; `Cook(change)` is a separate call. Rules, in order within one scan:
  - A source without a meta gets one. A broken, newer-version or wrong-type meta skips the asset with a warning — and an entry the table already had for that path is **kept**, never reported as removed.
  - Duplicate UUIDs: the copy with the **oldest creation time** (Win32 `GetFileAttributesExA`, because `std::filesystem` has no creation time) keeps the UUID; ties go to the path the table knows, then to the smaller path.
  - Unknown UUID → `Added`; known at another path → `Moved` (no re-cook); known at the same path → `Modified` only if a cook is needed.
  - Table entries not seen → `Removed`. Orphaned metas → warning, never deleted.
  - **A cook is needed** when the cooked file is missing, older than the source **or its `.meta`**, or written in an older format version. This also fixes two earlier gaps: a deleted cooked file was never re-cooked, and a format bump needed the cooked folder deleted by hand.
- [ ] `editor/src/asset_database.cpp/.hpp` — `Scan(sourceRoot, cookedDir)` (never cooks), `Find`, `FindBySourcePath` (tooling only; case- and slash-insensitive), `ForEach(AssetType, fn)`, `Warnings()`, `Snapshot()` for the watcher, `DisplayName()`.
- [ ] `tests/test_asset_scanner.cpp` — everything the original Step 3 listed (metas generated and existing ones byte-identical, the older duplicate keeps the UUID, orphaned meta reported and kept, a move is exactly one `Moved` with the cooked file untouched, a deletion is one `Removed` with the cooked file kept), plus: an idle rescan reports nothing, a duplicate of an already-known asset, deleting only the source, each re-cook trigger (missing, stale source, stale meta, old format version), a broken meta on a known asset, a wrong-type meta, 40 new sources in one scan, and a missing source root.

**Step 3b — Switch the editor to UUIDs** (the rest of the original Step 3 plus Step 4, delivered together)
- [x] **Event queue data loss fixed first.** `EventQueue::Enqueue` now returns `bool` and refuses a full queue or an oversized payload instead of dropping or truncating silently. `EVENT_QUEUE_MAX_PAYLOAD` lives in its own header (`event_payload.hpp`) so event definitions can `static_assert` against it without pulling `<Windows.h>` into every module. The watcher no longer uses `EventQueue`: it has an **unbounded** `std::vector` queue behind a mutex (events per poll grow with the asset count). The two EventQueue test files use a local payload struct instead of borrowing `AssetUpdatedEvent`.
- [x] `asset_events.hpp`: `UPDATED` (16) / `ADDED` (17) / `REMOVED` (18) / `MOVED` (19), all carrying `AssetID` + `AssetType`; `ADDED` and `MOVED` also carry the relative source path (`char[232]`, `ASSET_EVENT_PATH_SIZE`). Every payload is `static_assert`ed to fit a queue slot. **Deviation:** `AssetAddedEvent` carries the path too — the database needs it to insert the record.
- [x] `AssetWatcher` rewritten on `AssetScanner` and `std::thread` (the stop signal wakes the thread immediately instead of finishing the poll interval). `Init(sourceRoot, cookedDir, snapshot, pollMs, startThread)` — the unused `eventBus` parameter is gone. `Init` runs one `ScanOnce()` synchronously so stale files are cooked before the game loads. A `Modified` change is cooked **before** its `UPDATED` event is queued. **A failed cook is not retried every poll**: it waits until the source or `.meta` changes (or Recook All), so a broken file logs one error instead of two per second. Recook All forces a cook of every known asset.
- [x] `AssetDatabase::Subscribe(EventBus*)` — `ADDED` inserts, `MOVED` updates the path, `REMOVED` erases. `EditorUI` owns the database and the watcher and runs them in the Decision 7 order: scan → subscribe → watcher from the snapshot.
- [x] `MeshRegistry` / `TextureRegistry` are `ResourceRegistry<AssetID, …>` with `Init(cookedRoot)`; the traits build the path with `MakeCookedPath` and pass the ID to the loader. `ResourceRegistry::Init` passes its root to `Traits::Load`. **Deviation:** the loaders keep `INVALID_ASSET` as a default meaning "skip the identity check" — the registries always pass the ID, and the default is kept for format tests and tools instead of rewriting every loader test.
- [x] `GameModule` marks only the registry matching the event's type stale, on `UPDATED` and on `ADDED` (the retry path for assets requested before they existed).
- [x] Temporary `AssetID` constants in `GameModule` for `cube.obj`, `floor.obj`, `checkerboard.png` and `grid.png`, matching the committed `.meta` files.
- [x] The Materials panel names textures through the `AssetDatabase` (the registry only knows IDs).
- [x] **Scanner warnings are logged once, not every poll.** `AssetScanner` returns warnings without logging them; `AssetDatabase::Scan` logs its startup warnings, and the watcher logs only warnings that weren't there on the previous poll (an orphaned `.meta` used to be logged twice a second).
- [x] **A source moved without its `.meta` keeps its UUID** (found during verification — dragging only the visible file in Explorer is an easy mistake, and it used to leave an orphaned `.meta`, a new UUID and an extra cooked file). If, in one scan, exactly one `.meta` became orphaned (the table knew its source at that path until now) for a source with the same file name and type, and exactly one meta-less source has that name, the `.meta` is moved next to the source: a normal `Moved`, reported as a warning. Ambiguous cases, an orphan from an earlier scan, and the startup scan (no previous table) never adopt.
- [x] Commit the four `.meta` files; delete the old path-named cooked files
- [ ] Switch the CI pre-cook step to `--all`
- [x] Tests: `test_mesh_registry.cpp` rewritten for `AssetID` keys (unknown ID, header mismatch rejected without upload, same-ID reload, two IDs never alias, a missing cooked file that loads after `MarkStale`); `test_resource_registry.cpp` gains root pass-through and `AssetID` key checks; `test_event_bus.cpp` gains full-queue and oversized-payload checks; new `test_asset_watcher.cpp` (`ScanOnce()` only): Init cooks synchronously, idle poll is silent, the cook happens before `UPDATED`, one `MOVED` with the new path, one `REMOVED`, **40 new assets all arrive**, Recook All, a failed cook waits for an edit, a null bus, and the database following the events.

**Step 5 — Editor Assets panel**
- [x] Lists assets from `AssetDatabase` (name, type, folder; sorted by folder, then name; text filter; tooltip with source path and UUID) instead of scanning the cooked folder
- [x] Per-asset context menu: Rename…, Move to Folder…, Copy UUID, Reveal Source in Explorer (`ShellExecuteA` + `explorer /select`, links `Shell32`). Rename keeps the extension fixed (the asset type can't change). **Deviation / refinement of Decision 7:** the panel doesn't touch the files itself — it calls `AssetWatcher::RequestMove`, which the watcher carries out at the start of its next poll (source first, then `.meta`, so a half-finished move is still recovered by the moved-without-meta rule). Every change to the source tree therefore happens on the one thread that owns the table, and the poll then reports an ordinary `MOVED`. Refused: unsafe paths (`IsSafeRelativePath`: no `..`, drive letters or reserved characters), a changed extension, an existing target. A rename that only changes letter case is refused as "already exists" on Windows.
- [x] Warnings at the top: the latest watcher poll (`AssetWatcher::CurrentWarnings()`, thread-safe) plus startup notices from `AssetDatabase::Warnings()` that are no longer current (e.g. a resolved duplicate). The watcher is given the startup warnings in `Init` so it doesn't log them a second time.
- [x] "Clean Orphaned Files…": `FindOrphanedFiles` lists cooked files that are not `<uuid>.<ext>` of a known asset (including old path-named files) and `.meta` files without a source; a confirmation lists everything. Deletion goes through `AssetWatcher::RequestCleanOrphans`, which re-checks each file against its own table and keeps anything that is in use again by then.
- [x] "Recook All" goes through the watcher's UUID path
- [x] Tests: `FindOrphanedFiles` (unknown UUID, path-named leftover, wrong extension, source-less meta; a clean project finds nothing), `IsSafeRelativePath`, `RequestMove` (new folders + new name → one `MOVED`, `.meta` moved along; unsafe / type change / existing target / missing source all refused), `RequestCleanOrphans` keeps a file that is in use, `CurrentWarnings` follows the latest poll.

**Step 6 — Soak and verification** ✅
- [x] `engine.soak`: `test_asset_soak.cpp` — 500 rename / move cycles of one asset through six nested, sibling and root folders under three names, with `ScanOnce()` after each. The cycles rotate between the three real-world paths: the Assets panel (`RequestMove`), Explorer with the `.meta`, and Explorer without it (those cycles keep the file name — a *rename* without the `.meta` can't be recognised, by design). After every step: exactly one `MOVED` for the same UUID and the new path, zero `ADDED`/`REMOVED`/`UPDATED`, the `.meta` at the new location holds the original UUID, and the `AssetDatabase` agrees. At the end the cooked file has the same last-write time and size as after the first cook, and it is still the only cooked file. Runs in well under a second (no thread, no sleeping).
- [x] Verified in the editor: renames and moves through the Assets panel and in Explorer (with and without the `.meta`) keep the cube rendering with no re-cook; editing `checkerboard.png` hot-reloads under the same UUID; a new image gets a `.meta` and a UUID-named cooked file; Clean Orphaned Files removes leftovers after confirmation.
- [x] Test count updated below

**Out of scope (future phases):** `.noxmat` material assets (the `AssetType` enum and database are designed so a new asset type is one enum value plus a cook function), entity UUIDs in scene files, importer settings in `.meta` files (the OBJ handedness override has its parser hook already, `ObjParser::Parse(path, ObjHandedness)`), asset reference counting and unloading, and dependency tracking (e.g. re-cooking a material when its texture changes).

**Milestone:** Every source asset has a committed `.meta` with a permanent UUID. Cooked files are named by UUID and verified against their header. Registries and hot-reload events use `AssetID` only; no runtime code builds a path from an asset name. Renaming or moving an asset (with its `.meta`) is detected as a move and causes no re-cook and no broken reference. ✅ Reached 2026-09-28 — 391 unit tests in `engine.tests` + 15 in `engine.soak` = 406 total.

**Where Phase 13 ended up differing from the plan** (details in each step): the registry template covers meshes and textures only; `ReadMeta` distinguishes a newer-version meta from a broken one; Step 3 was split into a testable scanner (3a) and one switch-over delivery (3b, which absorbed Step 4); one `AssetScanner` serves both the startup scan and the watcher; the event queue no longer loses events silently; the watcher is the only thread that changes the source tree — including the panel's renames, moves and clean-ups; and a source moved without its `.meta` keeps its UUID. Found along the way: the OBJ importer now detects left-handed files, and asset hot reload had silently not worked since the queue-and-drain change.

### Project Layout additions

```
/
├── shared/
│   └── include/
│       ├── asset_id.hpp            # AssetID, AssetType, Generate/ToString/FromString, MakeCookedPath
│       ├── asset_meta.hpp          # AssetMeta, ReadMeta/WriteMeta, MetaReadResult
│       └── resource_registry.hpp   # ResourceRegistry<Key, Traits>, ResourcePath
│
├── engine/
│   └── core/
│       └── src/
│           └── assets/
│               └── asset_id.cpp
│
├── tools/
│   └── cooker/
│       └── src/
│           ├── asset_meta.cpp      # in engine.cooker.objects (nlohmann-json lives here)
│           └── asset_scanner.cpp/.hpp # change detection shared by the database and the watcher
│
├── editor/
│   ├── assets/
│   │   ├── cube.obj
│   │   ├── cube.obj.meta           # committed — holds the permanent UUID
│   │   └── …
│   └── src/
│       └── asset_database.cpp/.hpp # main-thread UUID ↔ source path table
│
├── assets/                         # cooked output — <uuid>.noxmesh / <uuid>.noxtex
│
└── tests/
    ├── test_resource_registry.cpp
    ├── test_obj_handedness.cpp
    ├── test_asset_id.cpp
    ├── test_asset_meta.cpp
    ├── test_cooked_assets.cpp
    ├── test_asset_scanner.cpp      # scanner + database
    ├── test_asset_watcher.cpp
    └── test_asset_soak.cpp         # engine.soak — 500 rename / move cycles
```

---

## Phase 14 — Scene Serialization & Play Mode ✅

Right now the scene is code, not data. `GameModule::Init` creates the floor and box, hardcodes which mesh and texture each one draws with, and destroys them again in `Shutdown`. Inspector edits are lost when the editor closes, and every `game.dll` hot reload tears the scene down and rebuilds it. The inspector can tweak things but the editor cannot *author* anything.

This phase makes the scene a file. Entities, hierarchy, transforms, mesh and texture references (as Phase 13 `AssetID`s), materials and rigidbodies are saved to a `.noxscene` file and loaded back. Rendering and physics become data-driven systems that iterate components instead of `game.dll` code that knows about two specific entities. On top of that, the editor gets an Edit / Play / Stop mode. Pressing Play snapshots the scene and Stop restores it. That is also the proper fix for the physics-vs-inspector fight that `lastPhysX/Y/Z` currently works around.

### Revisions after Phase 13 (2026-09-28)

The design below was written before Phase 13. Reviewing it against the engine as it is now kept Decisions 1–9, but changed the following. The steps further down already include these changes.

1. **Scenes are source data, in `game/assets/scenes/`.** The original plan put `default.noxscene` in `assets/scenes/`, but since Phase 13 `assets/` is the cooked output folder in the build directory (not committed, deletable). The asset scanner ignores unknown extensions, so a `.noxscene` gets no `.meta` and no cooking. (A scene can get its own UUID once scenes reference each other.)
2. **Asset hot reload moves from `GameModule` to the editor.** Today `GameModule` listens to `EVENT_ASSET_UPDATED` / `ADDED` and marks the registries stale. Once the editor owns the scene (Decision 7), textures and meshes must also reload when no game is loaded, so an editor-side `AssetReloader` takes over that subscription.
3. **Scene systems get their own OBJECT library, `engine.systems.objects`** (`engine/core/src/systems/`), linked only by the editor and the tests. `game.dll` links `engine.core.objects`, and an OBJECT library brings all of its object files into every target — putting the serializer, `RenderSystem` and `PhysicsSync` (and nlohmann-json) into `engine.core.objects` would have put them all into `game.dll`.
4. **One atomic file write.** `WriteFileAtomic(path, data, size)` in `engine.core` (temp file → `MoveFileExA` with `REPLACE_EXISTING | WRITE_THROUGH`), used by both `WriteMeta` and `SaveToFile`, instead of the `MoveFileExW` the original plan named: Phase 13 chose the ANSI API because every path in the pipeline is ANSI. The file dialogs use `GetOpenFileNameA` / `GetSaveFileNameA` for the same reason.
5. **Materials:** the Materials panel lists *every* texture asset from the `AssetDatabase`, not only loaded ones. Material edits set the scene's dirty flag, because materials are saved with the scene.
6. **Registries gain `Request(id)`**: register an ID and load it at the next `FlushPending`, without loading now. It lets code that runs mid-frame (an editor panel) ask for an asset without breaking the `UploadMesh` / `UploadTexture` frame-safety contract, and it is what `SceneAssets::EnsureLoaded` builds on.
7. **One shared test fake**, `tests/support/stub_renderer.hpp` (`RecordingRenderer`: counts uploads and destroys, records every `DrawMesh`), plus `tests/support/cooked_files.hpp`. The existing hand-written stubs move over as their files are touched.
8. **Test folders:** the serializer, render-system and physics-sync tests go into `tests/systems/`; the new `IScene` cases into `tests/modules/test_scene.cpp`.
9. **A scene referring to a deleted asset** keeps drawing what is loaded (Decision 9 of Phase 13); after a restart that entity draws nothing, without an error. The inspector shows a warning for a missing reference (Step 4).

**Delivery order.** Like Phase 13, every delivery leaves a working editor:

| Delivery | Contents | Editor after this |
|---|---|---|
| 1 | Step 1: components, `IScene` API, `MaterialAsset` → `AssetID`, `Request`, shared test fake | as before (the game still builds the scene) |
| 2 | Step 2: serializer, `WriteFileAtomic`, `engine.systems.objects` | as before; serializer fully tested |
| 3 | Step 3 + switch-over: `SceneAssets`, `RenderSystem`, `PhysicsSync`, `AssetReloader`; the editor loads `default.noxscene`, `GameModule` stops creating entities | scene from a file, rendered by the editor |
| 4 | Step 5: Play mode — **before** Step 4, because once the scene comes from a file physics must run somewhere | Play / Stop works |
| 5 | Step 4: File menu, dirty flag, scene tree editing, Mesh / Rigidbody inspector | full authoring |
| 6 | Step 6: soak and verification | |

### Design decisions

**1. Runtime handles are never written to disk.** `MeshHandle`, `TextureHandle`, `MaterialHandle`, `BodyID` and `EntityID` are slot indices that only mean something inside one process run. Texture and mesh handles even change on every hot reload, because `FlushPending` uploads a new resource and destroys the old one. The file stores *stable* references instead, and for assets that means the Phase 13 `AssetID`:

| Runtime value | Stored in the file as | Resolved on load by |
|---|---|---|
| `EntityID` | index into the file's `entities` array | serializer builds a `fileIndex → EntityID` table |
| `MeshHandle` | asset UUID string | `MeshRegistry::Load` / `Get(AssetID)` |
| `TextureHandle` | asset UUID string | `TextureRegistry::Load` / `Get(AssetID)` |
| `MaterialHandle` | index into the file's `materials` array | `MaterialRegistry::Create` per entry, index → handle table |
| `BodyID` | not stored — rigidbody *settings* are stored, bodies are created on Play | `PhysicsSync::Begin` |

Because references are UUIDs, renaming or moving an asset after a scene is saved does not break the scene. The trade-off is that a raw `.noxscene` is less readable than one full of paths; the inspector and the Assets panel show names instead.

**2. Components store `AssetID`s, and handles are looked up at draw time.** The new `MeshComponent` stores the mesh's `AssetID`, not a `MeshHandle`. The same change applies to `MaterialAsset`, which stores its texture's `AssetID`, not a `TextureHandle` (see Step 1). This is the only way to survive hot reload. With the current code, a texture hot-reload gives the texture a new handle while any `MaterialAsset` still holds the old, destroyed one. The cost is a registry lookup (a 16-byte compare over ≤ 64 entries) per draw, which is irrelevant at this scale. A cached handle plus a registry generation counter is the fix if profiling ever says otherwise.

**3. Text format (JSON), parsed with nlohmann-json.** A scene file is diffed and merged in Git, and read by a human when something breaks. A binary format like `.noxmesh` optimises for load speed, which does not matter yet. nlohmann-json is already in the build from Phase 13 (`.meta` files). Here it is used *only inside* `scene_serializer.cpp`, and its header is never included from `shared/include/`. It is parsed with `allow_exceptions = false` plus `contains()` / `is_*()` checks, so no exception can escape. That is DLL rule 2 applied even though the serializer is statically linked. A cooked binary `.noxscene` for shipping builds can come later, the same way `.obj` → `.noxmesh` works.

**4. Parse fully, validate, then apply (transactional load).** Loading happens in two stages. First, the JSON is parsed into an intermediate `SceneData` struct (plain vectors of records) and validated completely: version, index ranges, and enum strings. Only if that succeeds is the live scene cleared and rebuilt. A corrupt or half-written file therefore can never leave the editor with half a scene. The same pattern appears later in any serious loader (level streaming, save games).

**5. Parents come before children in the file.** The serializer writes entities depth-first, so every entity's `parent` index is smaller than its own index (or `-1` for roots). On load, "parent index < own index" is checked per entity. That single rule also makes cycles impossible to express, so no graph walk is needed to validate the hierarchy.

**6. The serializer does not touch the GPU.** `SceneSerializer` only talks to `IScene` and `MaterialRegistry`. Loading assets referenced by the scene is a separate step, `SceneAssets::EnsureLoaded`, called outside `BeginOffscreen`/`EndOffscreen` alongside `FlushPending`. This respects the `UploadMesh` frame-safety contract, and it means the serializer can be unit-tested with no renderer at all.

**7. The scene belongs to the editor, and `game.dll` only adds behaviour.** Entities are no longer created or destroyed by `game.dll`. The editor loads the scene; `RenderSystem` draws it; `PhysicsSync` simulates it during Play. `GameModule::Update` runs *only* in Play mode and finds entities it cares about by name. A `game.dll` hot reload therefore no longer destroys and recreates the scene. It only swaps behaviour code, which is what hot reload is for.

**8. Play mode is a serialized snapshot.** Pressing Play serializes the scene to an in-memory string. Pressing Stop destroys all bodies and deserializes the snapshot, so nothing that happened during Play survives. This is the same idea as play mode in Unity, where changes made while playing are thrown away on exit. It reuses the serializer rather than writing a second "copy the world" path. One consequence is that `EntityID`s change after Stop, so the editor clears the selection.

**9. Only root entities get simulated.** Jolt bodies live in world space, while the scene stores *local* transforms. For this phase, `PhysicsSync` only creates bodies for root entities with a `RigidBodyComponent`. A rigidbody on a parented entity is skipped with a one-time log warning. Collider sizes are explicit component values and are not derived from the entity's scale.

### `.noxscene` format (version 1)

```json
{
  "format": "noxscene",
  "version": 1,
  "materials": [
    { "name": "checker", "texture": "8b1d4f60-2c3a-4e7b-9d15-0a6e3f2c7b91", "tint": "FFFFFFFF" },
    { "name": "grid",    "texture": "c47e0a92-5f18-4b3d-a6c2-91d8e4f0b536", "tint": "FFFFFFFF" }
  ],
  "entities": [
    {
      "name": "Floor",
      "parent": -1,
      "order": 0,
      "transform": { "position": [0, -1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
      "mesh": "e2c95b07-1a4f-4d68-8b3e-7f0c2d9a6154",
      "material": { "index": 1, "tintOverride": "FFFFFFFF" },
      "rigidbody": { "shape": "box", "motion": "static", "halfExtents": [10, 0.5, 10] }
    },
    {
      "name": "Box",
      "parent": -1,
      "order": 1,
      "transform": { "position": [0, 5, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
      "mesh": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
      "material": { "index": 0, "tintOverride": "FFFFFFFF" },
      "rigidbody": { "shape": "box", "motion": "dynamic", "halfExtents": [0.5, 0.5, 0.5], "mass": 1.0 }
    }
  ]
}
```

These rules apply to every field:
- `format` must equal `"noxscene"`, and `version` must equal `NOX_SCENE_VERSION`. Either mismatch rejects the file, the same as the magic/version check in `.noxmesh`.
- `transform` is required. `mesh`, `material` and `rigidbody` are optional; a missing key means that component is absent.
- Asset references (`mesh`, material `texture`) are `AssetID` strings in the Phase 13 text form. A malformed UUID string rejects the file. A well-formed UUID that no asset has is accepted: the reference is kept and simply fails to resolve at draw time, so deleting an asset never makes a scene unloadable.
- Tints are the packed `uint32_t` written as 8 hex digits, exactly as stored in memory. They are *not* a CSS `#RRGGBB` colour, which avoids any byte-order reinterpretation.
- The `rigidbody` shape is one of `"box"` / `"sphere"` / `"capsule"`, with fields as in `BodyDesc` (`halfExtents`, `radius`, `halfHeight`). `motion` is one of `"static"` / `"dynamic"` / `"kinematic"`. Enums are stored as strings, not integers, so reordering an enum in C++ can never silently change a saved scene.
- An unknown top-level key or unknown entity key is ignored, so newer files still load in older builds. An out-of-range index, a bad enum string or a wrong array length rejects the whole file.
- A float round-trips exactly. The serializer uses nlohmann-json with **`float`** as its number type, so each value is written as the *shortest* text that reads back as the same float (`0.1`, not the `0.10000000149011612` a `double`-typed document would print) and is parsed straight to `float`, avoiding double-then-float double rounding. The round-trip tests use exact `==`, not an epsilon, and check that save → load → save is byte-identical.
- Number arrays (`position`, `rotation`, `scale`, `halfExtents`) are written on one line — `"position": [0.1, 5.0, 0.0]` — instead of one element per line.
- Rigidbody fields are written only when they apply: `halfExtents` for boxes, `radius` for spheres, `radius` + `halfHeight` for capsules, and `mass` for everything that isn't static. Missing optional fields load as the `RigidBodyDesc` defaults.

**Step 0 — Prerequisites** ✅
- [x] Phase 13 complete: `AssetID`, `.meta` files, UUID-keyed registries, and nlohmann-json in the build
- [x] Shader debug flags behind `_DEBUG` (done 2026-09-25). *(Still optional:* the CWD-relative shader path.)

**Step 1 — Components and `IScene` API** ✅ *(Delivery 1)*
- [x] `ShapeType` and `MotionType` moved from `i_physics.hpp` into `types.hpp`, so `i_scene.hpp` uses them without including the physics interface
- [x] `RigidBodyDesc` POD in `types.hpp`: `shape`, `motion`, `halfExtents`, `radius`, `halfHeight`, `mass` (defaults: a dynamic 1 kg box of half-extent 0.5). No position or rotation — those come from the transform.
- [x] `MeshComponent { AssetID mesh; }` and `RigidBodyComponent { RigidBodyDesc desc; }` in `scene_manager.hpp`
- [x] `IScene` gained `SetMesh` / `GetMesh` (`INVALID_ASSET` removes), `SetRigidBody` / `GetRigidBody` (`nullptr` removes; getters return `false` and leave the output untouched when the component is missing), `SetEntityName`, `GetAllEntities` (null buffer returns the total), `FindEntityByName` (exact, case-sensitive) and `Clear()`
- [x] `MaterialAsset` is now `{ char name[64]; AssetID texture; uint32_t tint; }`. **API as built:** `Create(name, AssetID texture = INVALID_ASSET, uint32_t tint = white)`, `SetTexture`, `SetTint` (replacing `SetMaterial(handle, Material)`), and `Resolve(MaterialHandle, const TextureRegistry*)`, which looks the texture's current handle up on every call; a null registry or an unloaded texture resolves to `INVALID_TEXTURE` with the material's tint. The temporary `GameModule::SyncMaterialTextures` workaround is deleted. The Materials panel picks from every texture asset in the database and calls `TextureRegistry::Request`.
- [x] `ResourceRegistry::Request(key)` (Revision 6)
- [x] Tests: 8 new `test_scene.cpp` cases (names, `GetAllEntities` counting and capacity, `FindEntityByName`, mesh and rigidbody round trips and removal, components independent of each other, `Clear()` then `CreateEntity`); `test_material_registry.cpp` rewritten for the new API plus a texture-resolution suite against a real `TextureRegistry` — including **`Resolve` following a texture hot reload to the new handle**; 4 `Request` cases in `test_resource_registry.cpp`. First users of `tests/support/`.

**Step 2 — Scene serializer** ✅ *(Delivery 2)*
- [x] OBJECT library `engine.systems.objects` in `engine/core/CMakeLists.txt` (`engine/core/src/systems/`), linked by the tests (and the editor from Delivery 3) only, with nlohmann-json `PRIVATE` (Revision 3)
- [x] `shared/include/file_utils.hpp` + `engine/core/src/io/file_utils.cpp`: `WriteFileAtomic` and `ReadWholeFile(path, out, maxSize)`. `WriteMeta` / `ReadMeta` now use them too, so there is one atomic-write implementation (Revision 4).
- [x] `shared/include/nox_scene.hpp` — `NOX_SCENE_VERSION = 1` and `SceneResult { bool ok; char message[256]; }`
- [x] `shared/include/scene_serializer.hpp` + `engine/core/src/systems/scene_serializer.cpp`, namespace `SceneSerializer`: `SaveToString`, `LoadFromString`, `SaveToFile`, `LoadFromFile` (errors are prefixed with the file path), `SaveSubtreeToString`, `LoadAdditiveFromString`. The header doesn't include nlohmann.
  - **Additive load, as built:** file roots become children of a given parent (or roots) and are placed *after* the existing siblings; `outFirstRoot` returns the first created root. A file material identical to an existing one (same name, texture and tint) **reuses** that material instead of creating a copy, so Duplicate doesn't multiply materials.
  - A material whose handle was deleted is not saved; the entity is saved without a material (it drew white anyway).
  - Names with invalid UTF-8 are written with U+FFFD instead of throwing; the serializer never throws.
- [x] Save writes entities depth-first by sibling order (Decision 5); sibling `order` values are written as positions 0…n−1. A material is written only if an entity references it, indices in first-use order.
- [x] Load is transactional (Decision 4): parse → `SceneData` → validate → only then `Clear()` + `MaterialRegistry::Shutdown()` + rebuild. Messages say where the problem is (`entities[1].parent: 1 is not < 1`, `entities[0].material.index: 5 is out of range (1 materials)`).
- [x] `tests/systems/test_scene_serializer.cpp` (31 cases): a rich scene (every shape and motion type, reordered siblings, a nested hierarchy, a shared and an unused material, awkward floats) compared field by field after a round trip; **save → load → save byte-identical**; the shared material still shares one handle; loading replaces the previous scene; an empty scene; a deleted material; an unknown mesh UUID; unknown keys; the example from this document; 14 rejection cases that each leave the scene untouched; Duplicate of a subtree (placement, hierarchy, material reuse); additive roots; a failed additive load; file round trip, missing file and broken-file messages. `tests/core/test_file_utils.cpp` (3 cases) covers the file helpers.

**Step 3 — Data-driven systems (render, assets, physics)** ✅ *(Delivery 3 — the switch-over)*
- [x] `SceneAssets::EnsureLoaded(IScene*, const MaterialRegistry*, MeshRegistry*, TextureRegistry*)`. **Deviation:** no `IRenderer` parameter — it doesn't load, it **`Request`s** every mesh and material texture, and the registries load them at their next `FlushPending`. All GPU uploads therefore stay at the one safe point in the frame, and `EnsureLoaded` can be called from anywhere on the main thread. Already-loaded IDs are left alone. Nothing is unloaded in this phase.
- [x] `RenderSystem::Draw(IScene*, const MeshRegistry*, const MaterialRegistry*, const TextureRegistry*, IRenderer*)` — mesh by `AssetID`, `Resolve` + `CombineTint`, world transform; an unloaded mesh is skipped silently, no material draws the white fallback. The editor calls it every frame between `BeginOffscreen` and `EndOffscreen`, before `game->Update`.
- [x] `class PhysicsSync` — `Begin` / `Step` / `OnTransformEdited` / `End`, plus `IsActive`, `BodyCount`, `BodyOf`. Bodies for root rigidbody entities only (parented ones are skipped with a warning per `Begin`); only **dynamic** bodies write back into their entities. Collider sizes come from the component, not the entity scale. *Wired into the editor in Delivery 4 (Play mode) — until then the scene is static.*
- [x] Editor-side `AssetReloader` (`editor/src/asset_reloader.cpp/.hpp`) subscribes to `EVENT_ASSET_UPDATED` / `ADDED` and marks the matching registry stale; `GameModule` no longer subscribes (Revision 2)
- [x] **The switch-over:** the editor loads `game/assets/scenes/default.noxscene` (`NOX_DEFAULT_SCENE`) after the registries are initialised, calls `EnsureLoaded`, draws with `RenderSystem` every frame, and releases the registries itself at shutdown. A missing or broken scene file logs a warning and starts empty. `default.noxscene` was written by the serializer and reproduces the old `GameModule::Init` setup (floor + box, same meshes, textures, positions and body settings, materials "Grid" and "Checker").
- [x] **`GameModule` cleanup (moved here from Step 5):** no asset constants, entities, bodies, materials, draws, physics step, edit-detection block or asset subscriptions any more; `GameState` is `{ score, levelIndex }`. The debug-draw demo finds the box with `FindEntityByName("Box")`. A hot reload therefore no longer touches the scene. (The first reload after this change logs a `LoadState size mismatch` once — the old blob no longer matches the smaller `GameState`.)
- [x] `tests/systems/test_physics_sync.cpp` (5 cases, real `engine.physics.dll`): body count after `Begin` with a parented rigidbody and a plain entity skipped; the default-scene box falls and rests at y ≈ 0 while the static floor doesn't move; `OnTransformEdited` teleports; `Begin` → `End` twice; calls without `Begin` or with null arguments are harmless.
- [x] `tests/systems/test_render_system.cpp` (9 cases) with the shared `RecordingRenderer`: only mesh entities draw; an unloaded mesh is skipped; the world matrix equals `GetWorldTransform` (through a rotated, scaled parent); the texture's current handle and `CombineTint(asset, override)`; no / deleted material → white; null arguments. `SceneAssets`: requests load only at `FlushPending`, already-loaded assets aren't reloaded, a missing asset loads once it exists.
- [x] `tests/systems/test_asset_reloader.cpp` (3 cases): `UPDATED` reloads a mesh (a texture-typed event with the same ID doesn't), `ADDED` loads a texture requested before it existed, nothing after `Shutdown`.
- [x] **Found while verifying (game.dll hot reload lost the game and its state):** `ScriptingModule::ReloadGame` saved state and shut the old game down *before* copying the new DLL. While the linker is still writing `game.dll` the copy fails (error 2 / 32), so the old game was already gone and its saved state thrown away — "0 bytes of state preserved" on the attempt that finally worked. Now the new DLL is copied and loaded first (`StageDLL`); only when that succeeds is the old game saved, shut down and unloaded, and the new one created (`ActivateDLL`) and given the state. A copy that fails keeps the current game running and is retried every 250 ms, up to 20 times. Temp copies get a counter in their name, because the old copy is now still loaded while the new one is made. Tests: a reload against an exclusively locked `game.dll` keeps the running game and its score, and the retry after unlocking carries the score over; two back-to-back reloads; "ReloadGame preserves state" now actually checks the score.
- [ ] Move the remaining hand-written `IRenderer` stubs (`test_mesh_registry`, `test_mesh_loader`, `test_cooker`, `test_cooked_assets`) to `RecordingRenderer` — deferred: they work, and each file will move over the next time it is touched

**Step 4 — Editor: files, entity editing, inspector** ✅ *(Deliveries 5a — files — and 5b — editing)*
- [x] **File** menu: New Scene (`Ctrl+N`), Open Scene… (`Ctrl+O`), Save Scene (`Ctrl+S`; Save As when the scene has no file yet), Save Scene As… (`Ctrl+Shift+S`), Exit — all but Exit disabled while playing. Win32 `GetOpenFileNameA` / `GetSaveFileNameA` filtered to `*.noxscene`, starting in `game/assets/scenes` (`NOX_SCENE_DIR`), with `OFN_NOCHANGEDIR` so a dialog never changes the working directory the cooked assets and the shader are loaded from (links `Comdlg32`).
- [x] `editor/src/scene_document.cpp/.hpp` — `SceneDocument`: current path, `New` / `Open` / `Save` / `SaveAs`, `DisplayName`, and unsaved-change tracking in two layers:
  - `MarkDirty()`, called by every inspector and Materials panel edit, drives the `*` in the window title (`Nox Editor - default*`, plus `[Playing]` while playing). Ignored while playing — Stop discards those edits.
  - `HasUnsavedChanges()` is **exact**: the scene serialized now vs. as last saved or opened. It is what New, Open and closing the editor ask, so an edit that forgot `MarkDirty` can never be lost silently, and one undone by hand doesn't prompt.
  - A failed `Open` leaves the scene, the path and the dirty state untouched.
- [x] "Unsaved Changes — Save / Discard / Cancel" before New, Open (menu, shortcut or Assets panel) and closing the editor. Save only continues if the save really happened (not cancelled in the dialog, not failed). **Closing:** the editor intercepts `WM_CLOSE` in its window procedure and asks first; File > Exit does the same, stopping Play first. **Escape no longer quits the editor** — it cancels dialogs and popups.
- [x] On startup the editor opens `game/assets/scenes/default.noxscene` through the document (so it is the current file); if that fails it starts an empty, untitled scene
- [x] Assets panel: a **Scenes** section listing `game/assets/scenes/*.noxscene` (re-scanned at most once a second); double-click opens one, through the unsaved-changes prompt
- [x] Every open / save result is logged; a failed load shows `SceneResult::message`
- [x] `tests/systems/test_scene_document.cpp` (11 cases): fresh document, Save As, Save without a file, Open (replaces, sets the path, notifies), a failed Open changes nothing, New, the dirty flag, **an unmarked edit found by the exact check**, an edit undone by hand, edits while playing, Save As into a missing folder
- [x] **Found while verifying 5a — nothing may depend on the working directory.** `OFN_NOCHANGEDIR` is documented as *ineffective for `GetOpenFileName`*: File > Open changed the working directory to the folder the user browsed to, and because the cooked folder was the relative path `"assets"`, the watcher cooked into `game/assets/scenes/assets/…`, one level deeper per Open. Fixed twice over: the cooked folder is now absolute (`<editor.exe folder>/assets`, resolved at startup) for the watcher, database and registries, and both dialogs restore the working directory afterwards (`WorkingDirectoryGuard`), which also covers the still CWD-relative shader path.
- [x] Scene tree (`editor/src/panels/scene_tree_panel.*`): right-click an entity for Create Child, Rename (`F2`, inline text field — Enter keeps, Escape cancels), Duplicate (`Ctrl+D`), Delete (`Del`); right-click empty space for Create Empty. New entities are selected and open straight into rename. Shortcuts work while the Scene Tree has focus. Everything is disabled while playing and marks the scene dirty. Edits are collected while the tree is drawn and applied afterwards. The fixed 256-root limit is gone.
- [x] **Delete removes the whole subtree** (decided 2026-09-28, like Unity, Unreal and Godot); `IScene::DestroyEntity` itself keeps moving children up, for any other caller. The operations live in `editor/src/scene_edit.*` (`SceneEdit::CreateEntity` — appended after the existing siblings, `DeleteSubtree` — children first, `IsInSubtree`, `Duplicate` — `SaveSubtreeToString` + `LoadAdditiveFromString`, the copy appended under the same parent, materials shared), so they are unit-tested without ImGui.
- [x] `IScene::GetParent(EntityID)` added (roots and unknown entities → `INVALID_ENTITY`); `SceneEdit` needed it and walking every entity to find a parent was quadratic.
- [x] Inspector **Mesh** section: every mesh asset from the `AssetDatabase` by name (tooltip: source path), plus "(none)". Picking one calls `SetMesh` and `MeshRegistry::Request` — the same safe-point loading `SceneAssets::EnsureLoaded` uses.
- [x] Inspector **Rigidbody** section: Add Rigidbody (a dynamic 1 kg box), shape, only the sizes the shape uses (box half extents / sphere radius / capsule radius + half height, all ≥ 0.001), motion, mass (not for static), Remove Rigidbody. Disabled while playing — bodies are built from these settings when Play starts. A rigidbody on a parented entity shows "Not simulated: only root entities get a physics body" (Decision 9).
- [x] Inspector warnings for a mesh or material texture whose asset no longer exists (Revision 9): the entity is simply not drawn / drawn untextured
- [x] Tests: `tests/systems/test_scene_edit.cpp` (7 cases — creation order at the root and under a parent, `DeleteSubtree` of a root and of a middle entity leaving parent and siblings, unknown entities, `IsInSubtree`, `Duplicate` of a subtree with every component and a shared material, `Duplicate` of a root and of an unknown entity); `GetParent` in `test_scene.cpp`

**Step 5 — Play mode and `game.dll` cleanup** ✅ *(Delivery 4 — built before Step 4)*
- [x] `editor/src/play_controller.cpp/.hpp` — `PlayController` with `Mode { Edit, Play, Paused }`, owning the snapshot string and the `PhysicsSync`:
  - **Play**: `SaveToString(snapshot)` (if that fails: stay in Edit, logged) → `PhysicsSync::Begin` → Play
  - **Per frame** (`Update(dt, game)`): Play → `PhysicsSync::Step(dt)` then `game->Update(dt)`; Paused → only a requested single step, with a fixed `1/60` s; Edit → nothing. `game` may be null. The editor calls it *before* `RenderSystem::Draw`, inside the offscreen pass, so the scene is drawn where physics left it; the scene is drawn in every mode.
  - **Pause / Resume / StepOnce**
  - **Stop**: `PhysicsSync::End` → `LoadFromString(snapshot)` → `SceneAssets::EnsureLoaded` → Edit → `onSceneRestored` (the editor clears the selection, because entity IDs change). Closing the editor while playing stops first, while physics and the registries are still alive.
- [x] Viewport toolbar: Play / Pause / Resume / Step / Stop, a "PLAYING — changes are discarded on Stop" (or PAUSED) label, and an orange (playing) or blue (paused) 3 px border around the image
- [x] While playing, File > New / Open / Save are disabled (the scene-tree actions don't exist until Step 4, which must disable them the same way). Inspector transform edits are forwarded to `PlayController::OnTransformEdited` → `PhysicsSync::OnTransformEdited`.
- [x] `GameModule` cleanup — done in Delivery 3 (see Step 3)
- [x] `game_context.hpp`: `game.dll` *may* store the context; every pointer stays valid from `Init` until `Shutdown` returns, and a fresh context is passed after every hot reload
- [x] Scripting test: hot-reloading `game.dll` (and even unloading it) leaves the scene's entities and transforms unchanged
- [x] `tests/systems/test_play_controller.cpp` (8 cases, real Jolt, counting fake game): Edit runs nothing; Play creates the bodies and steps physics and the game; **Stop restores the authored scene exactly** (transform `==`, a renamed entity, an entity spawned while playing, a material tint changed while playing) and destroys every body; Pause freezes both, Step advances exactly one frame; a transform edit while playing teleports the body; invalid transitions are ignored; five Play → Stop rounds in a row; Play without a game loaded still simulates.

**Step 6 — Soak and verification** ✅ *(Delivery 6)*
- [x] `tests/soak/test_scene_soak.cpp` in `engine.soak` (fixed random seeds, so every failure reproduces):
  - **1,000 Play → Stop cycles** (real Jolt) on the default scene plus three stacked boxes, stopping after 1–45 frames so bodies are stopped while falling, colliding and resting. The scene serializes to exactly the authored text (every 100 cycles and at the end — every transform identical), the entity and material counts never change, no body is left, and the process handle count stays within 10 of its warmed-up value.
  - **5,000 random entities** — random hierarchy (deep chains and wide fans), transforms, meshes, 40 materials with random tints, rigidbodies of every shape and motion type — survive save → load → save **byte-identically** (about 2 MB; well under a second).
  - **2,000 random scene-tree edits** (create root, create child, duplicate, delete subtree, rename) — afterwards duplicates still share their materials, and save → load → save is still exact.
- [ ] Run the soak and ASAN nightly job and check it covers the new tests *(CI configuration is outside this repository snapshot)*
- [x] Verified in the editor: entities authored with mesh, material and rigidbody, saved, and identical after a restart; Play → they fall → Stop → back at their authored positions; File menu, unsaved-changes prompt, scene tree editing and hot reload all checked during Deliveries 3–5b
- [x] Test count updated below

**Housekeeping after Phase 14** (2026-09-28)
- [x] The last four hand-written `IRenderer` stubs (`test_mesh_loader`, `test_cooker`, `test_cooked_assets`, `test_mesh_registry`) replaced by `RecordingRenderer`, which gained last-upload capture (`lastVertexCount`, `lastIndexCount`, `firstVertex`, `firstIndex`). An `IRenderer` change now touches one test file.
- [x] The renderer finds `mesh_shader.hlsl` next to `engine.renderer.dll` by absolute path (`GetModuleHandleExW` + `GetModuleFileNameW`) instead of the working directory — the last path in the engine that depended on it. A missing shader logs the full path it looked for.
- [x] The project-layout tree and the abbreviated `tests/CMakeLists.txt` above updated for the grouped `tests/` folders
- [x] CI (`.github/workflows/ci.yml`): a **Cook game assets** step runs `engine.cooker.exe --all game\assets build\Debug\bin\assets` after the build, so a broken `.meta` or a duplicate UUID in the real assets fails the run; the build now also compiles `editor`, `engine.cooker`, `engine.platform` and `engine.debugdraw` (editor-only code was never compiled by CI); the nightly job already builds `engine.physics` for the scene soak. The Discord message names the failing stage.
- [x] **Test names must be ASCII and must not contain `;`** — a **Check test names** step enforces it before anything is built. Found while wiring CI: nine Phase 13–14 test names used `→` (the known Windows-runner code-page problem) or `;`, which CMake treats as a list separator, splitting a CTest name in two halves that each match no test and so pass *vacuously*. All renamed (`->`, `,`).

**Out of scope (future phases):** undo/redo (serialized snapshots make a cheap first version possible later), prefabs, standalone `.noxmat` material asset files, entity UUIDs, asset reference counting and unloading, cooked binary scenes, simulated rigidbodies on parented entities, auto-fitting colliders to mesh bounds, and multiple or streamed scenes.

**Milestone:** The editor opens `default.noxscene` and shows the floor and box without `game.dll` creating anything. A new entity with a mesh, material and rigidbody can be authored, saved, and restored exactly after restarting the editor. Pressing Play simulates the scene and Stop returns it to its authored state. Hot-reloading `game.dll` no longer rebuilds the scene. `GameModule` contains only gameplay code. ✅ Reached 2026-09-28 — 489 unit tests in `engine.tests` + 18 in `engine.soak` = 507 total.

**Where Phase 14 ended up differing from the plan** (details in each step): the nine revisions after Phase 13 (scenes in `game/assets/scenes`, an editor-side `AssetReloader`, a separate `engine.systems.objects` library, one `WriteFileAtomic`, `Request`-based loading, a shared test renderer); Play mode was built before the editing tools; `SceneAssets::EnsureLoaded` requests instead of loading, so it needs no renderer; the `GameModule` cleanup moved into the switch-over; the serializer writes floats in their shortest exact form; unsaved changes are tracked by a dirty flag *and* an exact comparison; Delete removes the whole subtree; and `IScene::GetParent` was added. Found along the way: a `game.dll` hot reload that failed while the linker was still writing threw the running game and its state away, and a Windows file dialog could move the working directory the cooked assets were resolved against — both fixed and tested.

### Project Layout additions

```
/
├── shared/
│   └── include/
│       ├── nox_scene.hpp          # NOX_SCENE_VERSION, SceneResult
│       ├── scene_serializer.hpp   # Save/Load to string or file (no nlohmann in the header)
│       ├── scene_assets.hpp       # EnsureLoaded — loads assets a scene references
│       ├── render_system.hpp      # Draws every entity with a MeshComponent
│       └── physics_sync.hpp       # Entity ↔ Jolt body lifetime + transform sync
│
├── engine/
│   └── core/
│       └── src/
│           └── systems/          # engine.systems.objects — editor + tests only, never game.dll
│               ├── scene_serializer.cpp
│               ├── scene_assets.cpp
│               ├── render_system.cpp
│               └── physics_sync.cpp
│
├── editor/
│   └── src/
│       └── play_controller.cpp/.hpp   # Edit / Play / Paused state machine + snapshot
│
├── game/
│   └── assets/
│       └── scenes/
│           └── default.noxscene       # checked in — replaces GameModule::Init's hardcoded setup
│
└── tests/
    ├── support/
    │   ├── stub_renderer.hpp          # RecordingRenderer — the shared IRenderer fake
    │   └── cooked_files.hpp           # write minimal cooked files for registry tests
    └── systems/
        ├── test_scene_serializer.cpp
        ├── test_render_system.cpp
        └── test_physics_sync.cpp
```

---

## Phase 15 — Scene View Tools ✅

The editor can load, edit and save scenes, but selection and transforms only happen through the Scene Tree and Inspector. This phase turns the viewport into a real scene view: split editor and game views, select by clicking, move objects with gizmos, see the selection highlighted — and moves debug rendering into a dedicated showcase scene.

**Order and why.** Picking, gizmos and the outline all build on each other and are editor-only tools that belong in the scene view. The view split therefore comes first, so those tools are built in the right panel instead of being moved later. Mouse capture is a small, isolated quick win done before everything else. The debug showcase scene is independent of the rest and goes last.

### Step 1 — Hide and lock the mouse during camera fly ✅
- [x] While the right mouse button is held in the viewport: hide the cursor and keep it at the position where the drag started
- [x] Drive the camera from raw mouse deltas (`WM_INPUT` / Raw Input), not cursor movement, so rotation doesn't stop at the screen edge
- [x] On release: restore the cursor at the original position and make it visible again
- [x] Also release on focus loss (Alt+Tab, a modal popup) so the cursor can never get stuck hidden
- [x] Tell ImGui not to change the cursor while flying (`ImGuiConfigFlags_NoMouseCursorChange` for the duration)

**Milestone:** holding RMB flies the camera with no visible cursor and unlimited rotation; releasing puts the cursor back where it was.

### Step 2 — Scene view and game view panels ✅
- [x] **Renderer views** (A): `IRenderer::CreateView / DestroyView / ResizeView / ViewNeedsResize / BeginView / EndView / CopyViewSRVTo`. Each view is a `RenderView` (colour + depth + per-frame command list); `DEFAULT_VIEW` is created in `Init` and backs the legacy `*Offscreen` calls. `SetCamera` applies to the open view; `DrawMesh` / `DrawDebugLines` outside a view are ignored. The debug-line budget is per frame, shared by all views. `BeginView` twice for one view in a frame is refused (allocator reset hazard).
- [x] **Camera component** (B): `CameraDesc { fovYDegrees, nearPlane, farPlane, primary }`, `IScene::SetCamera / GetCamera / GetPrimaryCamera(&count)` (lowest EntityID among primaries wins). Saved as an optional `"camera"` key in `.noxscene` (no version bump). Inspector section with Add / Remove, Primary checkbox and warnings for several or no primary cameras. `camera_math.hpp` (header-only): `CameraMath::ViewFromWorld` (camera looks down local −Z, +Y up, scale removed) and `CameraMath::Projection`.
- [x] **Panels** (C): the old Viewport is now the **Scene** view (`SceneViewPanel`, editor camera, mouse lock, debug draw, labels, Play toolbar) rendering into `DEFAULT_VIEW`. New **Game** view (`GameViewPanel`) renders the primary camera into its own view (ImGui SRV slot 2), docked as a tab next to Scene; shows "No camera in scene" without one; skipped while closed or a hidden tab. Play brings the Game tab to the front and both views get the play-mode border.
- [x] Editor-only rendering (debug draw and labels) goes to the Scene view only; `debugDraw->Render(dt)` runs exactly once per frame
- [x] Debug rendering in the Game view: a "Debug" checkbox in the Game view's toolbar (off by default). `IDebugDraw::Render(dt)` is split into `Draw()` (per view, no ageing, snapshots labels) and `Advance(dt)` (once per frame, after the last view), so one-frame shapes reach both views and timed shapes age once. Labels in both views use `PanelUtils::DrawDebugLabels` with that view's matrices
- [x] `ViewportPanel` renamed to `SceneViewPanel` (`scene_view_panel.hpp/.cpp`, `EditorUI::sceneView`, `GetSceneViewSize`) — housekeeping

**Milestone:** both panels are docked side by side; moving the editor camera changes only the Scene view, and the Game view shows the scene through the scene's camera entity.

### Step 3 — Entity picker ✅
- [x] Object-space bounds per mesh: computed in `D3D12Renderer::UploadMesh` (every load and hot reload passes through it), read with `IRenderer::GetMeshBounds(handle, min, max)` — no `.noxmesh` format change
- [x] `editor/src/picking.hpp/.cpp` (pure, no ImGui or renderer): `Picking::RayFromViewport(ndc, view, proj)` unprojects the near and far plane; `Picking::IntersectAABB` slab test; `Picking::PickEntity(scene, ray, boundsFn)` tests each mesh entity in its LOCAL space (ray through the inverse world matrix, direction not renormalised so t stays a world distance) — boxes follow rotation and scale exactly; zero-scale entities and unloaded meshes are skipped
- [x] Scene view: left press + release on the image without dragging (ImGui drag threshold), not while flying; NDC from the letterboxed image rect, so the black bars never pick; the ray uses the matrices the view was rendered with
- [x] `SceneViewPanel::onEntityPicked` → `SceneTreePanel::SetSelected`; empty space clears the selection
- [x] `tests/systems/test_picking.cpp`: ray-vs-box (hit, miss, behind, inside, parallel), viewport ray (centre, directions, project → unproject), entities (closest of two, scale, rotation, children, skipped entities)
- [ ] Later: expand the Scene Tree to reveal a picked child; ray-vs-triangle or GPU ID-buffer picking for overlapping/hollow meshes

**Milestone:** clicking an object in the Scene view selects it in the Scene Tree and Inspector.

### Step 4 — Gizmos (ImGuizmo) ✅
- [x] ImGuizmo from vcpkg (`imguizmo`, `find_package(imguizmo)`, `imguizmo::imguizmo` on the editor); `ImGuizmo::BeginFrame()` right after `ImGui::NewFrame()` in `EditorUI::BeginFrame`
- [x] Drawn over the letterboxed Scene view image with the matrices it was rendered with (`mat4` is row-major for row vectors: the memory layout ImGuizmo expects)
- [x] `SceneGizmo` (`editor/src/scene_gizmo.hpp/.cpp`) owns the gizmo: state, snap steps, `Manipulate`, `DrawControls`, shortcuts; the only file that includes `<ImGuizmo.h>`. Knows nothing about panels or selection
- [x] Move / Rotate / Scale buttons and the World / Local toggle live in the Scene view's play toolbar, right-aligned (`PlayToolbar::Draw(play, trailing, width)`); W / E / R while the view is hovered and not flying (WASD fly keys don't switch modes); World / Local toggle — scale is always local
- [x] Hold Ctrl to snap: 0.5 units, 15 degrees, 0.1 scale
- [x] Handedness: ImGuizmo assumes a right-handed view (camera looks down −Z); ours is D3D left-handed. `Manipulate` passes `view × D` and `D × proj` with `D = diag(1, 1, −1, 1)` — the product is unchanged, but ImGuizmo sees the correct camera facing, so the rotation rings' visible halves match the grabbable part
- [x] A press on a handle or the toolbar never picks (`ImGuizmo::IsOver/IsUsing`, `ImGui::IsAnyItemHovered`); handles are disabled while flying
- [x] World → local: `local = world * inverse(parentWorld)`, then `Math::DecomposeTRS` (new, the inverse of `Math::TRS`; gimbal-safe; tested); only the field the operation changes is written back
- [x] Edits go through `SceneViewPanel::onTransformEdited` → `SceneDocument::MarkDirty` and `PlayController::OnTransformEdited` (same as the Inspector)
- [ ] Known limit: a child under a parent with rotation AND non-uniform scale has a sheared world matrix; decomposing it loses the shear (same limitation as most engines)

**Milestone:** a selected object can be moved, rotated and scaled in the Scene view; the Inspector shows the new values and the scene is marked unsaved.

### Step 5 — Selection outline ✅
- [x] `IRenderer::DrawOutline(meshes, worldMatrices, count, OutlineStyle)` between `BeginView`/`EndView`, after the scene; `OutlineStyle { color, widthPixels, hiddenAlpha }`
- [x] Mask + edge technique: each view has an R8G8 mask (same size, SRV at `MAX_TEXTURES + view` in the texture heap). Mask pass reuses the mesh root signature and **the mesh VS bytecode** (bit-identical depth, so LESS_EQUAL against the scene depth has no z-fighting): R = visible parts (depth-tested, no write), G = the whole silhouette (no depth). Edge pass: full-screen triangle, every pixel outside the silhouette searches a disc of `widthPixels` in the mask; alpha-blended outline colour, dimmed by `hiddenAlpha` where the selection is behind other geometry. Constant pixel width at any distance
- [x] `SelectionOutline` (`editor/src/selection_outline.hpp/.cpp`): the selected entity plus all descendants with a loaded mesh, drawn as one outline; called in the Scene view only, before debug lines. Theme accent, 2 px × DPI scale
- [x] `tests/systems/test_selection_outline.cpp`: nothing selected, single entity, whole hierarchy, skipped entities, one outline call per selection
- [ ] Later: outline colour / width in editor settings; hover highlight and multi-select reuse `DrawOutline`

**Milestone:** the selected entity has a clean accent-coloured outline in the Scene view only.

### Step 6 — Debug-draw showcase scene ✅
- [x] Marker component `DebugShowcaseComponent` (scene module; one `bool` member because the registry's `AddComponent` returns a reference, which EnTT doesn't give for empty tag types)
- [x] `IScene::SetDebugShowcase(id, enabled)`, `HasDebugShowcase(id)`, `FindDebugShowcase()` (lowest EntityID if several)
- [x] Saved as an optional `"debugShowcase": true` entity key — written only when set, no format version bump; a non-boolean rejects the file
- [x] Inspector: "Debug Showcase" section (closed by default) with Add / Remove and a warning when another showcase entity is used instead
- [x] The demo moved out of `game.dll` into the editor: `DebugShowcase` (`editor/src/debug_showcase.hpp/.cpp`, a member of `EditorUI`). It exercises the engine's debug drawing — an editor tool, not gameplay — so it now also runs in Edit mode. `main.cpp` calls `ui.debugShowcase.Update(scene, debugDraw, dt)` in the Scene view right before `debugDraw->Render(dt)`. It draws only when `FindDebugShowcase()` finds an entity, with every station laid out relative to that entity's world position (movable with the gizmo); the ring / arc / arrow still follow the entity named "Box". `GameModule` no longer draws anything
- [x] `game/assets/scenes/debug_showcase.noxscene`: created in the editor (open `default.noxscene`, select or create an entity at the floor's centre, Inspector > Debug Showcase > Add, add a Camera if there is none, File > Save As)
- [x] Tests: component set / has / remove / find (`test_scene.cpp`), round trip, no key when unset, `false`, rejection (`test_scene_serializer.cpp`)

**Milestone:** opening the showcase scene shows every debug-draw primitive; other scenes show none.

*Later:* this is the smallest form of per-scene behaviour. If more scene-specific logic appears, it can grow into a general "scene script" component that names which game system to run.

### Housekeeping after Phase 15 ✅
- [x] **Renderer frame safety.** `m_frameInFlight` was declared but never set, so the documented "no uploads mid-frame" check never ran. Checking the real call paths showed the contract itself was wrong: editor actions (File > Open, the Inspector's mesh picker) run inside `EditorUI::BeginFrame`, i.e. between `BeginFrame` and `EndFrame`. Now:
  - `m_frameInFlight` is set in `BeginFrame` and cleared at the end of `EndFrame`
  - `UploadMesh` / `UploadTexture` are allowed at any time — each upload executes and is waited for before it returns, so it finishes before the frame's lists are submitted (contract comments corrected)
  - `DestroyMesh` / `DestroyTexture` mid-frame are **deferred** to the end of `EndFrame` (`pendingDestroy` flag, slot not reused, skipped by later draws this frame) — freeing a resource that already-recorded lists reference would hang the device
  - `Resize`, `CreateView`, `ResizeView`, `DestroyView` mid-frame are refused with a log line
- [x] `ViewportPanel` → `SceneViewPanel` (files, class, `EditorUI::sceneView`, `GetSceneViewSize`)
- [x] Check the gizmo rotation direction on X, Y and Z after the handedness fix (manual)
- [x] Completion recorded: **Phase 15 complete on 2026-09-30** (commit: `_fill in_`)

### Notifications for this phase
Following the [notification checklist](#checklist-for-new-features):
- Game view with no camera → message in the panel (visible, so no toast)
- Old `.noxscene` / `.noxmesh` versions after the format bumps → covered by the existing Load failed / Cook failed toasts
- Gizmo edits during play mode → no toast (visible), same as the Inspector
- ImGuizmo or outline shader failing to initialise → Warning toast, feature disabled

---

## Roadmap

Agreed order after Phase 15 (2026-09-30). Each item builds on the one before it.

1. **Phase 16 — Static analysis in CI.** Done before the large refactor below, because a big mechanical change is exactly where silent regressions slip in.
2. ✅ **Phase 17 — Component system & reflection** *(complete 2026-10-05, see the Phase 17 section)*. One phase, designed together. Reflection describes a component (fields, types, metadata such as "this `AssetID` must be a Mesh"); a type-erased component registry lets both the engine and `game.dll` register components without touching engine code. Makes the serializer, the Inspector and `game.dll` hot reload generic. Design points:
- Stable, explicit component names (`"nox.Transform"`, `"game.Health"`) hashed for identity — never EnTT's default `type_id` across DLLs. The same name is the `.noxscene` key.
- Hot reload: serialize game-owned components through reflection before `game.dll` unloads, re-register and restore after reload (fields matched by name).
- Migrate the existing components one at a time; keep the `.noxscene` v1 loader until all are moved (format v2).
- Resolve the `GameContext` ownership item here.
3. **Phase 18 — Content Browser.** Designed 2026-10-05, see the Phase 18 section: Unreal-style browser next to the Assets panel, file and folder management, import, drag-and-drop onto fields / scene view / Scene Tree. Rendered thumbnails later, reusing the render-view path.
4. **Materials as assets.** `.mat` files with a `.meta` and UUID (Phase 17 Decision C, option C2): a new asset type in the cooker, database and watcher; `nox.Material` references a material by asset ID; existing scenes' `materials` tables migrate to files; the Content Browser gains *New Material*.
5. **Editor billboards.** Icon per component type from reflection metadata; icons are assets; picking tests billboard screen rects before mesh bounds.

---

## Phase 16 — Static Analysis in CI

**Goal:** every nightly run analyses all first-party code with MSVC `/analyze` and reports the warning count, so regressions like F2 (static-in-recursion) and F9 (row-pitch revert) are flagged the day they land.

### Design decisions
- **MSVC `/analyze` first, `clang-tidy` later.** It uses the compiler and headers the project already builds with (D3D12, Win32), needs no second toolchain, and runs from a CMake preset. `clang-tidy` (with `compile_commands.json`, which both presets already export) is a possible follow-up for modernize/readability checks.
- **A separate `analyze` preset and build directory.** `/analyze` roughly doubles compile time; normal Debug/Release builds are unaffected.
- **Controlled by one CMake option**, `NOX_STATIC_ANALYSIS` (OFF by default), applied with `add_compile_options` next to the `/W4 /WX` line. vcpkg ports are built by vcpkg and are not analysed.
- **Third-party headers are not analysed:** `/analyze:external-` combined with the existing `/external:anglebrackets`.
- **Analysis warnings never fail the build:** `/analyze:WX-` overrides `/WX` for C6xxx/C26xxx only. Normal compiler warnings stay errors.
- **Non-blocking at first.** The job reports; it doesn't gate. Once the baseline is zero (fixed or suppressed with a reason), it becomes blocking so new warnings fail the run.

### Step 1 — Build support
- [ ] `NOX_STATIC_ANALYSIS` option in the root `CMakeLists.txt` adding `/analyze /analyze:external- /analyze:WX-`
- [ ] `analyze` configure + build preset in `CMakePresets.json` (inherits `debug`, `build/Analyze`)
- [ ] Local run: `cmake --preset analyze && cmake --build --preset analyze 2>&1 | tee analyze.log`

### Step 2 — Baseline triage
- [ ] First local run: record the warning count per module here
- [ ] Fix real defects; each gets a line in this section with `file:line`
- [ ] False positives: `#pragma warning(suppress: C6xxx) // reason` on the line, never a file-wide disable
- [ ] Record the baseline count here

### Step 3 — Nightly CI job
- [ ] `static-analysis` job in `.github/workflows/ci.yml` (nightly schedule + manual trigger), `continue-on-error: true`
- [ ] Counts unique `warning C6…` / `C26…` / `C28…` / `C33…` lines (a header warning repeats per translation unit), writes the list to the job summary and uploads the log as an artifact
- [ ] Discord message includes the count, as the other stages do

### Step 4 — Make it blocking
- [ ] When the baseline reaches zero: remove `continue-on-error` and fail the job on any analysis warning
- [ ] Tick the Priority 5 item and the carried item in *Fixes & Next Steps*

**Milestone:** the nightly job analyses every first-party target, the baseline is zero, and a newly introduced analysis warning fails the run.

---

## Phase 17 — Component System & Reflection ✅

**Goal:** a component is declared once — in the engine or in `game.dll` — and from that one declaration the serializer, the Inspector, play mode and hot reload all handle it. No engine file changes when `game.dll` adds a component.

### Design decisions
- **Stable string names are identity.** Every component has an explicit name (`"nox.Transform"`, `"game.Health"`). Its FNV-1a 64-bit hash is the runtime `ComponentTypeID`, and the name itself is the `.noxscene` key. EnTT's `type_id`/`type_hash` is never used across a DLL boundary. Two registrations with the same hash is a hard error at registration time, with both names in the message.
- **Reflection is data, not codegen.** A component is described at runtime by a `ComponentInfo`: name, hash, size, alignment, flags, and an array of `FieldInfo` (name, `FieldType` tag, offset, metadata). No external parser or code generator.
- **One line per component.** A component is a plain struct plus one macro that lists its fields once:
  ```cpp
  struct Health {
      float current = 100.f;
      float max     = 100.f;
      bool  invulnerable = false;
  };
  NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)
  ```
  The macro (a FOR_EACH variadic macro, written in-house) stringifies each field name and takes its member pointer, which gives the C++ type (mapped to a `FieldType` by a trait — an unsupported type is a `static_assert`) and the offset. Default member initialisers are the defaults for *Add Component* and for fields missing on load. The name string is explicit on purpose: it is the save-file key, so renaming the C++ type must not change it.
- **Metadata is optional and separate.** Only components that need ranges, asset kinds, validation or conditional fields add a `NOX_META` block; fields are referenced by member pointer, never listed a second time:
  ```cpp
  NOX_META(CameraComponent) {
      r.Meta(&CameraComponent::fovYDegrees).Range(1.f, 179.f).Angle();
      r.Validate([](const CameraComponent& c, ValidationError& e) { /* far > near */ });
  }
  ```
  Enums use `NOX_REFLECT_ENUM(ShapeType, "Box", "Sphere", "Capsule")` (values must be 0..N-1 in order) and are saved by name, not value. Components without fields use `NOX_TAG_COMPONENT(DebugShowcase, "nox.DebugShowcase")`.
- **Macro rules.** The macros go at namespace scope, in the type's own namespace, with its unqualified name. Everything they define is `inline`, so they may sit in a header. At most 32 fields per component.
- **Per-DLL collection, explicit registration.** `NOX_COMPONENT` appends its descriptor to a list local to its own DLL through a static initialiser — it never touches the engine. Each DLL then registers its whole list in one explicit call: `RegisterAllComponents(*ctx.components, ComponentOwner::Game)` in `GameModule::Init`, and the engine's equivalent at startup. No registration runs before the registry exists, and the hot-reload order stays explicit.
- **Gameplay code stays typed.** Systems use `scene->Get<Health>(entity)`, a thin template over `GetComponentData` with the ID computed at compile time. Reflection is used by the editor, serialization and hot reload — never per frame in gameplay.
- **A closed set of field types.** `Bool`, `Int32`, `UInt32`, `Float`, `Vec3`, `Vec4`, `AssetID`, `Enum`, `FixedString` (a `char[N]`). Colours are not a separate type: a `uint32_t` (packed RGBA8) or `vec4` field gets `.Color()` metadata, because `uint32_t` can't map to two field types. The serializer and Inspector each implement these once. A type not in the list can't be reflected — add it to the list instead.
- **Field metadata** covers what the Inspector and validation need: `AssetKind` for `AssetID` fields (Mesh, Texture, …; used by the asset browser in the next roadmap item), min/max range, step, an angle flag (stored as degrees, shown as degrees), a tooltip, and `Hidden` / `ReadOnly`.
- **Engine-owned registry and storage.** `ComponentRegistry` lives in `engine.core`, reaches `game.dll` through `GameContext`, and is not owned by `game.dll`. Game components are stored by `engine.scene` in type-erased dense storage (size + alignment from `ComponentInfo`). The only code pointers into `game.dll` are the optional construct-default / destruct functions, and those are removed before the DLL unloads (see Step 6). This avoids instantiating EnTT storage templates inside `game.dll`, whose vtables would dangle after a reload.
- **Game components are plain data.** Reflected types only — no `std::string`, no owning pointers, no `std::vector`. This keeps them trivially copyable and relocatable, so storage can memcpy them and hot reload only has to go through serialization. Engine components may stay as normal EnTT components with hand-written accessors; they register the same `ComponentInfo` so serialization and the Inspector treat them identically.
- **Entity-level data stays outside components.** `name`, `parent` and `order` remain entity fields in `.noxscene`, as in v1. The scene-level `materials` array also stays where it is.
- **Format v2 alongside v1.** `.noxscene` v2 stores `components: { "nox.Transform": {…}, … }` per entity. The v1 loader stays and converts into the same intermediate `SceneData`. Saving always writes v2. Unknown component names on load are a Warning (kept as raw JSON and written back on save), not an error, so a scene survives opening in a build where a game component no longer exists.
- **Validate before touching live state, same as v1.** The reflected loader parses and checks every field (type, range, `AssetKind`) into `SceneData` before `scene->Clear()`.

### Step 1 — Reflection core ✅
- [x] `shared/include/reflection.hpp`: `FieldType`, `FieldInfo`, `FieldMeta`, `ComponentInfo`, the C++-type → `FieldType` trait, and the `NOX_COMPONENT` / `NOX_META` / `NOX_REFLECT_ENUM` macros
- [x] Per-DLL descriptor list filled by `NOX_COMPONENT` / `NOX_META`, plus `RegisterAllComponents(registry, owner)` (inline in `component_registry.hpp`, so it reads the calling DLL's list)
- [x] `shared/include/component_registry.hpp` + `engine/core/src/ecs/component_registry.cpp`: `Register`, `Unregister`, `UnregisterAllOwnedBy`, `Find(hash)`, `Find(name)`, `Find<T>()`, iteration in registration order. Fixed capacity (256), no allocation — `game.dll` calls it on the engine's instance.
- [x] FNV-1a 64 hash as `constexpr`, so a component's ID is known at compile time
- [x] Tests (`tests/core/test_reflection.cpp`, 28 cases): field names, offsets and types from `NOX_COMPONENT` on a dummy struct, `NOX_META` attaching to the right field, enum names, duplicate-name and hash-collision rejection, lookup by name and hash, unregister then re-register

### Step 2 — Registry ownership & `GameContext` ✅
- [x] `ComponentRegistry*` added to `GameContext`; `GameModule::Init` calls `RegisterAllComponents(*ctx.components, ComponentOwner::Game)`. Update the ownership comment in `game_context.hpp` to cover it (engine-owned, valid from `Init` until `Shutdown` returns).
- [x] Each registration records its owner (`Engine` or `Game`). `UnregisterAllOwnedBy(ComponentOwner::Game)` exists for the reload path. *(Owner tracking and `UnregisterAllOwnedBy` were built and tested in Step 1.)*
- [x] Resolve and tick the carried `GameContext` ownership item in *Fixes & Next Steps*
- [x] Tests: registering through the context, owner tracking, `UnregisterAllOwnedBy`
- [x] `EditorApp` owns the `ComponentRegistry`, registers the engine's components (`ComponentOwner::Engine`) before loading `game.dll`, and logs an error at shutdown if any `Game` entry survived the unload
- [x] `ScriptingModule::UnloadDLL` calls `UnregisterAllOwnedBy(ComponentOwner::Game)` before `FreeLibrary` — every path that frees `game.dll` (unload, hot-reload swap, failed `Init`) goes through it. `engine.scripting` now links `engine.core.objects`.
- [x] `game.Health` declared in `game/src/components/health.hpp` so registration is testable now; Step 7 finishes it end to end
- [x] Tests: `Scripting - component registration` (5 cases: registered as `Game`, reload replaces instead of duplicating, unload keeps engine entries, a failed stage keeps the running game's entries, `GameContext{}` without a registry still works) and the soak case *ReloadGame 200 times keeps exactly one registration per game component*

### Step 3 — Generic component access in `engine.scene` ✅
- [x] `IScene` gains `AddComponent(entity, const ComponentInfo&)`, `RemoveComponent`, `HasComponent`, `GetComponentData(entity, typeId, expectedSize)`, `GetComponentTypes`, `GetEntitiesWith`, `GetComponentLayout` and `RemoveComponentType`, plus typed wrappers `Add<T>` / `Get<T>` / `Has<T>` / `Remove<T>` for gameplay code. `AddComponent` takes the info rather than a registry lookup, so `engine.scene` doesn't depend on the registry.
- [x] Type-erased dense storage in `SceneManager`: one pool per `ComponentTypeID` (bytes + entity list + entity → slot map), swap-with-last removal. A pool stores the size, alignment and a copied name — never a pointer into the declaring DLL — so game components survive a `game.dll` reload as plain bytes. Alignment above 16 (`__STDCPP_DEFAULT_NEW_ALIGNMENT__`) is refused.
- [x] `GetComponentData` checks the caller's `sizeof(T)` against the pool, so a stale layout reads as absent instead of as garbage
- [x] `DestroyEntity` and `Clear` release generic components; `Clear` keeps pool layouts for the reload check
- [x] `DropMismatchedComponentTypes` (`shared/include/component_layout.hpp`), called by `ScriptingModule::ActivateDLL` after the new `game.dll` registers: removes every registered type whose pool layout no longer matches. Values are lost for those types until Step 6 migrates them by field name; unregistered types are left alone.
- [ ] *(→ Step 5)* Engine components answer the same generic calls. Deferred: they are still EnTT components with typed accessors, and the adapter is designed together with their migration.
- [x] Tests (`tests/modules/test_scene_components.cpp`, 15 cases): default construction, re-add keeps the value, invalid/destroyed entities, swap-removal keeps neighbours, growth to 1000 instances, destroy and clear, type and entity listing, layout mismatch, invalid and over-aligned infos, data surviving its `ComponentInfo`, `RemoveComponentType`, `DropMismatchedComponentTypes`

**Known gap until Step 4:** Play → Stop and scene save/load go through the v1 serializer, which doesn't know generic components yet, so they are cleared by Stop and not saved. Nothing uses them yet.

### Step 4a — Reflected serializer ✅
- [x] Generic components are saved per entity under an optional `components` object, keyed by component name, each field by name. An optional key, so `.noxscene` stays at version 1 until Step 5 changes the format. Encoding per `FieldType`: bool, integer, number, `[x, y, z]` / `[x, y, z, w]`, AssetID as a UUID string or `null`, enums by name, `char[N]` as a string, `uint32_t` with `.Color()` as 8 hex digits like the material tints. Fields whose `VisibleIf` is false are not written.
- [x] Reading builds each component on its default value (`construct`), reads the fields present, and checks type, range and the component's `Validate` — all inside the existing parse-then-apply transaction, so an invalid value rejects the whole file and leaves the live scene untouched. Errors name the location (`entities[3].components.game.Health.max: 0 is outside 1 to 100000`).
- [x] An unknown FIELD of a known component is skipped with a warning (the code removed it); an unknown COMPONENT is kept as raw JSON and written back on save
- [x] The serializer finds the registry through the scene: `IScene::SetComponentRegistry` / `GetComponentRegistry` (the editor sets it at startup). No serializer signature changed, so Play/Stop, Save/Open and Duplicate pick up components with no caller changes — which closes the Step 3 gap.
- [x] `IScene` unresolved components: `SetUnresolvedComponent`, `GetUnresolvedComponentCount`, `GetUnresolvedComponent`; cleared by `DestroyEntity` and `Clear`. A component that was unresolved becomes a real one the next time the scene is loaded with its type registered (also on Play → Stop).
- [x] `SceneSerializer::ResolveUnresolvedComponents(scene)` turns unresolved components into real ones for every type registered now. Needed because the editor opens the default scene *before* `game.dll` registers its components: `main.cpp` calls it right after `LoadGame`, and `EditorUI::OnGameReloaded` after every hot reload (a rebuild may add types). A component that fails validation stays unresolved, with a warning.
- [x] Tests (`tests/systems/test_scene_serializer_components.cpp`, 13 cases): exact round trip of every field type, JSON encoding, no `components` key when empty, `VisibleIf`, defaults for missing fields, unknown fields, 13 invalid-value cases (each leaves the scene untouched), unresolved kept and written back, unresolved becoming real, Duplicate, the Play snapshot round trip, unresolved bookkeeping

### Step 4b — Reflected Inspector
- [ ] Inspector: one generic `DrawComponent(info, data)` drawing every field from its `FieldType` and metadata (range, angle, colour, enum combo, tooltip, read-only, `VisibleIf`)
- [ ] *Add Component* / *Remove* driven by the registry; unresolved components listed read-only with their name
- [ ] Edits call `SceneDocument::MarkDirty`, like the existing Inspector fields

### Step 5 — Migrate the engine components

**Goal:** the six engine components — Transform, Mesh, Material, RigidBody, Camera, DebugShowcase — are described by reflection like `game.Health`. The serializer and the Inspector then have one code path for every component, the six hand-written serializer and Inspector sections go away, and `.noxscene` moves to version 2.

**What does not change:** the typed `IScene` calls (`GetWorldTransform`, `GetMesh`, `SetRigidBody`, …) stay, and stay as fast as they are. RenderSystem, PhysicsSync, the gizmo, picking and game code keep using them. This step changes how the six components are *described*, not how the engine reads them every frame.

Three decisions come first. Each lists the options considered; the recommended one is marked, and the choice is recorded here before code is written.

#### Decision A — Where engine component data lives

The generic API (Step 3) reads components through `GetComponentData(entity, typeId, size)`. Today that only reaches the pools; the six engine components are EnTT components.

| | A1. Keep EnTT storage, add a native-component table **(recommended)** | A2. Move them into the generic pools |
|---|---|---|
| How | `SceneManager` keeps a small table: type ID → `{get, add, remove, has}` function pointers, instantiated once per EnTT type (`try_get<TransformComponent>` …). Every generic call checks this table before the pools. | `TransformComponent` etc. become pool components; the typed calls read through the pools. |
| Per-frame cost | Unchanged: typed calls still use EnTT directly. | Every typed read becomes an `unordered_map` lookup (Transform is read for every entity, every frame, and recursively for world transforms). |
| Code | ~100 lines in `SceneManager`, no change to any system. | Rewrite of every typed accessor and of the hierarchy walk. |
| Two storage paths? | Yes — engine types in EnTT, game types in pools. Hidden behind the same `IScene` calls. | No — one path. |

**Recommended: A1.** The two paths are invisible to callers, and the per-frame cost of A2 lands exactly where the engine is busiest. Requirement on the six structs: the reflected struct must be the EnTT component itself (so `GetComponentData` returns a pointer straight into EnTT storage). `RigidBodyComponent { RigidBodyDesc desc; }` and `CameraComponent { CameraDesc desc; }` therefore become the `Desc` types themselves (or wrap exactly one member at offset 0, which is the same bytes); the typed `SetRigidBody` / `GetCamera` calls keep working unchanged.

Generic order: `GetComponentTypes` lists the native components first, in a fixed order (Transform, Mesh, Material, RigidBody, Camera, DebugShowcase), then the pools in creation order. That is the Inspector's section order and the order in saved files.

#### Decision B — Where the `NOX_COMPONENT` declarations live

`NOX_COMPONENT` adds a component to the list of every module that compiles it. `nox.Transform` must be registered exactly once, and never as `Game`.

| | B1. In `engine.scene`, registered by the scene **(recommended)** | B2. In a header the editor compiles |
|---|---|---|
| How | The six declarations sit in `engine/scene/src/engine_components.cpp`, next to the EnTT types. A new `IScene::RegisterComponents(ComponentRegistry&)` calls `RegisterAllComponents(registry, ComponentOwner::Engine)` *inside* `engine.scene.dll`, so it registers that DLL's list. `main.cpp` calls it once, before `LoadGame`. | The declarations sit in an editor-side header; the editor's `RegisterAllComponents(…, Engine)` (already in `main.cpp`) picks them up. |
| Where the `ComponentInfo`s live | In `engine.scene.dll`, which is loaded for the editor's whole lifetime. | In `editor.exe`. |
| Risk of double registration | `game.dll` never compiles `engine/scene/src`. | Anything else including the header registers them again. |
| Description next to the data | Yes — same module as the EnTT types. | No — described in one module, stored in another. |

**Recommended: B1.** It keeps the description next to the storage it describes, and `game.dll` cannot reach the file.

Consequence for the tests: `engine.scene.objects` is linked into `engine.tests` and `engine.soak`, so their component lists also gain the six `nox.*` components. `test_reflection.cpp` counts `registered == 4` — it changes to look up its own `test.*` components by name instead of counting everything.

Game code that wants an engine component generically (`scene->Get<T>`) would need `NoxComponentName` visible; it doesn't need it now (the typed calls exist), so the engine types stay out of `shared/include`.

#### Decision C — The Material component

`MaterialComponent { MaterialHandle handle; uint32_t tintOverride; }` stores a **runtime handle** into `MaterialRegistry` — something reflection can't save on its own. v1 files save it as an index into the file's `materials` table, which is built while saving.

| | C1. A `.Material()` field flag **(recommended)** | C2. Materials get a permanent ID | C3. Leave Material hand-written |
|---|---|---|---|
| How | A `uint32_t` field (a `MaterialHandle`) with `.Material()` metadata, the same way `.Color()` marks a packed colour — `MaterialHandle` is a `uint32_t` alias, so a separate field type couldn't tell them apart. The serializer writes it as an index into the file's `materials` table — exactly what v1 does today — and the Inspector draws a combo of the `MaterialRegistry`, like the Material section does. | Materials become assets with a UUID (`.mat` files with `.meta`); components store the ID like `AssetID`. | Material keeps its own serializer and Inspector code; the other five migrate. |
| Work | Small: one branch in the `UInt32` case of each `switch` (write, read, Inspector). | Large: a new asset type in the cooker, the database, the watcher and the Materials panel. | None now. |
| Game components | Can reference materials too (e.g. a weapon trail's material). | Same. | No. |
| Leaves special cases | None. | None. | One component the generic paths skip. |

**Recommended: C1.** It reuses the existing `materials` table and the existing Material combo; the file layout of materials doesn't change. C2 is the better long-term model and fits the asset browser (roadmap item 3) — it can replace C1 later without touching components, because only the `.Material()` field's read/write would change.

#### `.noxscene` version 2

```json
{
  "format": "noxscene",
  "version": 2,
  "materials": [ { "name": "Grid", "texture": "e40e…", "tint": "FFFFFFFF" } ],
  "entities": [
    {
      "name": "Box", "parent": -1, "order": 1,
      "components": {
        "nox.Transform": { "position": [0.0, 5.0, 0.0], "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0] },
        "nox.Mesh":      { "mesh": "50f43bc6-…" },
        "nox.Material":  { "material": 1, "tintOverride": "FFFFFFFF" },
        "nox.RigidBody": { "shape": "Box", "motion": "Dynamic", "halfExtents": [0.5, 0.5, 0.5], "mass": 1.0 },
        "game.Health":   { "current": 80.0, "max": 100.0, "invulnerable": false }
      }
    }
  ]
}
```

- `name`, `parent`, `order` stay entity fields; `materials` stays top-level.
- Every entity has `nox.Transform` (required). A v2 file without it is rejected.
- Enums are saved by their reflected names (`"Box"`, `"Dynamic"`), not the v1 lowercase strings.
- **Loading:** version 1 and 2 are both accepted. The v1 parser stays and fills the same `SceneData`; v1 keys (`transform`, `mesh`, `material`, `rigidbody`, `camera`, `debugShowcase`) are converted into the corresponding `nox.*` components. Saving always writes version 2. Opening and saving a v1 scene is the upgrade path; no converter tool.
- `NOX_SCENE_VERSION` becomes 2; the reader accepts `1..NOX_SCENE_VERSION`.

#### Editor behaviour the generic Inspector must keep

The hand-written sections do things beyond drawing fields. Each survives as a small per-type **editor extension** (`editor/src/component_extensions.cpp`): a table from component name to optional hooks, used by the generic Inspector. Game components can get entries too.

| Component | Hook | Behaviour kept |
|---|---|---|
| `nox.Transform` | `required` | No ✕ button, not in *Add Component* |
| `nox.Transform` | `onEdited` | While playing: `PlayController::OnTransformEdited` (teleport the body) |
| `nox.Mesh` | — | Mesh `Request` on pick is already done by the generic `AssetID` field (Step 4b) |
| `nox.Material` | `drawAfter` | "texture asset no longer exists" warning |
| `nox.RigidBody` | `editableWhilePlaying = false` | Disabled while playing, with "Stop playing to change rigidbodies" |
| `nox.RigidBody` | `drawAfter` | "Not simulated: only root entities get a physics body" |
| `nox.Camera` | `onAdded` | The first camera in the scene becomes primary |
| `nox.Camera` | `drawAfter` | Several-primaries / no-primary warnings |
| `nox.DebugShowcase` | `drawAfter` | Explanation text, several-showcases warning |

Camera's `far > near` rule moves into its `NOX_META` `Validate` (the serializer already runs it). The near/far drag bounds that keep them apart are replaced by the Validate rejection ("Not applied: far must be greater than near").

### Step 5 — Checklist (after Decisions A–C are confirmed)

**5a — Infrastructure** ✅
- [x] `.Material()` field flag (Decision C): `FieldFlags::Material` on `uint32_t` fields. Saving converts the handle into an index into the file's `materials` table (adding the material to it, as the v1 Material section does); `null` = no material or a deleted one. Loading checks the index against the table and converts it back to a handle. An unresolved component resolved later (no table at hand) accepts `null` but keeps an index unresolved. Inspector: combo of the `MaterialRegistry`, like the Material section.
- [x] `engine/scene/src/engine_components.cpp` (empty until 5b) + `IScene::RegisterComponents(ComponentRegistry&)`, which runs `RegisterAllComponents(…, Engine)` inside `engine.scene.dll` (Decision B). `main.cpp` calls it right after creating the scene — before any scene is opened and before `LoadGame` — replacing the editor-side `RegisterAllComponents` call.
- [x] `test_reflection.cpp` looks up its own components by name instead of counting the whole list
- [x] Editor extension table (`editor/src/component_extensions.hpp/.cpp`, empty until 5b) and its use in the Inspector: `required` hides the close button and the *Add Component* entry, `editableWhilePlaying = false` greys the section out while playing, `onAdded` / `onEdited` / `drawAfter` hooks
- [x] *(→ done in 5b, with `nox.Transform`)* Native-component table in `SceneManager` (Decision A)
- [x] Tests: `Material()` only on `uint32_t` (`test_reflection.cpp`); material field saved as a table index and loaded as a handle, none/deleted as `null`, out-of-range index rejected, resolving later (`test_scene_serializer_components.cpp`)

**5b — Migrate, one component per commit** (first: the native-component table from 5a; then each: register it, delete its hand-written serializer and Inspector code, run the serializer, play-controller and scene-soak tests)
- [x] Native-component table (Decision A): `NativeComponent` entries (`get` / `add` / `remove` / `list` over EnTT, plus size and alignment) defined in `engine_components.cpp`; every generic `IScene` call checks it before the pools. `GetComponentTypes` lists natives first, in table order. `RemoveComponentType` and `DropMismatchedComponentTypes` never drop a native type.
- [x] `SceneManager::RegisterComponents` registers exactly the components that have a native entry (not the module's whole list), so test executables that compile `engine.scene.objects` don't register their test components as `Engine`
- [x] `nox.Transform` — position, rotation (`Angle`), scale. Extension: `required`, `onEdited` → `PlayController::OnTransformEdited`. The hand-written Transform section is gone; the Inspector draws Engine-owned components at the top and Game-owned ones at the bottom. Until 5c the serializer skips Engine-owned components in `components` (they are still written by their v1 keys). New `ComponentRegistry::IsOwnedBy`.
- [x] Tests (`test_scene_components.cpp`, `Scene - native components`, 5 cases): registration as `Engine` and only engine components, generic data aliasing the typed transform both ways, no removal, entity listing and layout, never dropped after a reload
- [x] `nox.Mesh` — `AssetID` with `Asset(AssetType::Mesh)`; no extension (the generic asset combo `Request`s the mesh and warns about a deleted asset). A `nox.Mesh` added from the Inspector starts as "(none)": `GetMesh` now reports an invalid ID as no mesh, so rendering, asset requests and the v1 serializer (which would otherwise write an all-zero UUID the loader rejects) treat it as absent. Hand-written Mesh section removed.
- [x] `nox.Camera` — fovY (`Range(1, 179)`, `Angle`), near, far, primary; `Validate` far > near. `CameraComponent` is now `using CameraComponent = CameraDesc;` (reflection can't reach into a nested `desc` member); the typed calls are unchanged. Extension: `onAdded` (a camera added while another is primary stops being primary), `drawAfter` (several / no primary warnings). Near/far are no longer kept apart by drag bounds: an edit with far <= near is rejected ("Not applied: …"). Field names in files become the member names (`fovYDegrees`, `nearPlane`, `farPlane`) from v2. Hand-written section removed.
- [x] `nox.Material` — handle (`.Material()`), tintOverride (`.Color()`). Extension `drawAfter`: no-material / deleted-material notes and the missing-texture warning. A `nox.Material` set to "(none)" keeps the component (renders white); the v1 writer only saves assigned materials, as before. Hand-written section removed.
- [x] `nox.RigidBody` — shape and motion as enums (`NOX_REFLECT_ENUM`, saved by name), halfExtents / radius / halfHeight with `Range` and `VisibleIf` per shape, mass with `VisibleIf` motion != Static. `RigidBodyComponent` is now `using RigidBodyComponent = RigidBodyDesc;`. Extension: `editableWhilePlaying = false` (also hides it from *Add Component* while playing), `drawAfter` root-only warning. Hand-written section removed — the Inspector now has no per-component code.
- [x] Tests: registration, enum names, `VisibleIf` per shape and motion, generic ↔ typed for Material and RigidBody, all six engine components registered and listed in table order
- [x] `nox.DebugShowcase` — tag component (`NOX_TAG_COMPONENT`); extension `drawAfter`: explanation and several-showcases warning. Added and removed like any component now, instead of the section's own Add / Remove buttons. Hand-written section removed.
- [x] Tests: registration and metadata, generic ↔ typed agreement for both (including Mesh "(none)"), table order, a "(none)" mesh saving and loading (`test_scene_components.cpp`, `test_scene_serializer_components.cpp`)

**5c — Format v2** ✅
- [x] `NOX_SCENE_VERSION = 2`, new `NOX_SCENE_MIN_VERSION = 1`; the reader accepts 1 and 2, the writer always writes 2
- [x] Writer: an entity is `name`, `parent`, `order` and `components` — every component, engine ones first in the scene's order. The v1 keys are no longer written; the v1 enum-name helpers for writing are gone (v2 uses the reflected names `"Box"`, `"Dynamic"`, …). Capture no longer reads the typed calls: everything goes through `GetComponentTypes` + reflection.
- [x] Reader: the v1 keys (`transform`, `mesh`, `material`, `rigidbody`, `camera`, `debugShowcase`) are only read for version 1 files (and applied with the typed calls, as before); version 2 ignores them. A v2 entity must have a registered `nox.Transform` — missing or unresolved is a rejection, not an entity silently at the origin.
- [x] Decision for bare scenes: every `SceneManager` fills its own registry with the engine components in its constructor. `GetComponentRegistry` returns the registry set with `SetComponentRegistry` (the editor's: engine + game), otherwise that one — so tests, the soak and tools that never set a registry can still save and load.
- [x] Field names in v2 are the C++ member names: `nox.Camera` writes `fovYDegrees` / `nearPlane` / `farPlane`, `nox.Material` writes `handle` (the materials-table index)
- [x] Tests (`test_scene_serializer.cpp`, `SceneSerializer - version 2`, 6 cases): v2 has every component and no v1 keys, a v1 entity using every v1 key upgrades to an identical scene and is stable from then on, the rich scene round-trips exactly, missing `nox.Transform` rejected, v1 keys ignored in v2, engine-component validation (Validate, enum names, material index). Existing tests updated for v2 output: wrong version is now 3 / 0, the showcase marker is `nox.DebugShowcase`, a plain entity writes just `nox.Transform`, an empty `nox.Mesh` saves as `null`, and `Addable` on a bare scene offers the engine components.
- [ ] Re-save `game/assets/scenes/*.noxscene` as v2 (open + save in the editor)

### Follow-up — Components need no registration step
A component header only registers if some `.cpp` includes it, which used to mean adding an `#include` to `game_module.cpp` for every component — an easy step to forget, and the component would then silently not exist.

- [x] `game/CMakeLists.txt` globs `src/components/**/*.hpp` (`CONFIGURE_DEPENDS`, so a new or deleted header is picked up by an ordinary build) and generates `build/.../game/generated/game_components.cpp` that includes them all. `file(CONFIGURE)` only rewrites it when the list changed, so normal builds don't recompile it.
- [x] Adding a game component is now: create `game/src/components/<name>.hpp` with the struct and its `NOX_COMPONENT` line. No include, no CMake edit, no `Register` call. Subfolders work (`components/combat/hitbox.hpp`).
- [x] `game_module.cpp` no longer includes component headers; gameplay code includes a component's header only where it uses the type.
- Rule: a header in `src/components/` must be self-contained (include what it uses), since the generated file includes it on its own.
- [x] Engine components the same way: one header each in `engine/scene/src/components/` (`transform.hpp`, `mesh.hpp`, `material.hpp`, `rigidbody.hpp`, `camera.hpp`, `debug_showcase.hpp`) holding the EnTT struct and one macro. `NOX_ENGINE_COMPONENT(Type, "nox.Name", order, fields...)` is `NOX_COMPONENT` plus a native-table entry that registers itself (`engine/scene/src/native_component.hpp`); `NOX_REQUIRED_ENGINE_COMPONENT` can't be removed, `NOX_ENGINE_TAG_COMPONENT` has no fields. The `order` number (10, 20, … 60 for the existing six) replaces "position in the hand-written table" — self-registration order across files isn't stable, the Inspector and file order must be. `engine/scene/CMakeLists.txt` generates the include-everything `.cpp` like `game/`. `engine_components.cpp` is gone; `scene_manager.hpp` includes the six headers for its typed calls.
- Adding an engine component: create `engine/scene/src/components/<name>.hpp`. Typed `IScene` calls stay a separate, deliberate step — only for components another module reads every frame. The headers stay inside `engine.scene` (not `shared/include`) so `game.dll` can never compile them and register `nox.*` twice.

### Step 6 — Hot reload of game components
**Goal:** rebuilding `game.dll` while the editor runs keeps every game component's values, even when the rebuild changed the struct — fields matched by name, not by byte offset. Until now (Step 3) values survived only an unchanged layout; a changed one was dropped by `DropMismatchedComponentTypes`.

**Decision — who runs the snapshot:** the reflected JSON read/write lives in the serializer (`engine.systems.objects`, editor-side), but the reload happens inside `engine.scripting.dll`. Options: **A.** a before-unload callback on `IScripting`, so the editor snapshots with the serializer — small, and the same shape as the existing reload / reload-failed callbacks; **B.** move reflected read/write into a module both can link — cleaner long-term, a larger refactor for the same result. **Chosen: A.**

- [x] `IScripting::SetBeforeUnloadCallback`: fired in `ReloadGame` after the new DLL was staged and before the old game's `SaveState` / `Shutdown` / unload — the last moment its components are registered. Not fired on a first load, on `UnloadGame`, or when staging fails (the old game keeps running).
- [x] `SceneSerializer::SnapshotComponents(scene, owner, &snapshot)`: every component of that owner on every entity → JSON by field name (all fields, including ones `VisibleIf` hides; material fields as live handles), then `RemoveComponentType` for each of the owner's types — the bytes wouldn't match a changed struct.
- [x] `SceneSerializer::RestoreComponents(scene, snapshot)`: through the scene's current registry; fields matched by name, new fields keep their defaults, removed fields are skipped and counted, `Validate` runs. A component the new build doesn't register, or whose stored values it rejects, is kept as an unresolved component (and comes back via `ResolveUnresolvedComponents` when a later build has it). Destroyed entities are skipped.
- [x] Editor (`EditorUI`): `OnGameBeforeUnload` snapshots `ComponentOwner::Game`; `OnGameReloaded` restores, then resolves; `OnGameReloadFailed` restores too (if the old game was already unloaded, the components come back as unresolved data). `DropMismatchedComponentTypes` stays in `ActivateDLL` as a safety net — with the snapshot taken, it finds nothing to drop.
- [x] Warning toast after a reload that skipped fields or kept components unresolved, with counts; details in the Console
- [x] Tests: `SceneSerializer - hot-reload snapshot` (7 cases: a changed struct keeps values by name, hidden fields kept, a dropped component kept unresolved and restored by a later build, rejected values kept unresolved, material handles kept, destroyed entities skipped, only the requested owner); `test_scripting.cpp`: the callback fires once per reload, before the reload completes, with the old components still registered, and not on load / unload
- [x] The "field renamed" soak case is covered by the unit tests above instead: a soak reloads the same `game.dll` build, which can't change a struct between reloads. The existing *ReloadGame 200 times* soak keeps covering registration across reloads.
- [x] The "Game-owned info after Shutdown" hard assert is the Step 2 shutdown check in `main.cpp` (Error log)

### Step 7 — First real gameplay component ✅
- [x] `game.Health` (current, max, invulnerable) defined only in `game/src/components/health.hpp` — the struct, one `NOX_COMPONENT` line, and an optional `NOX_META` (ranges, tooltip, `current <= max`)
- [x] Without changing any engine or editor file, it shows in *Add Component*, edits in the Inspector, saves and loads, survives Play → Stop, and survives a hot reload with its values intact — including a reload that changed its struct (Step 6). Verified in the editor while testing Steps 4–6.

### Notifications for this phase
- [x] Hot reload dropped a field or a component → Warning toast with the counts; details in the Console (Step 6)
- [x] Adding or removing a component in the Inspector → no toast (visible); a rejected edit is shown under the component (Step 4b)
- [ ] Duplicate component name / hash collision at registration → Error toast. *Not done:* logged as an Error (`RegisterAllComponents`) but no toast — registration happens inside `game.dll`, which has no access to the editor's notifications.
- [ ] Unknown component in a loaded scene → Warning toast, once per load. *Not done:* unknown components are kept as unresolved data and shown in the Inspector as "(not registered)", but loading doesn't announce them.

### Project Layout additions
```
shared/include/
├── reflection.hpp            # FieldType, FieldInfo, ComponentInfo, NOX_COMPONENT / NOX_META
├── component_registry.hpp    # ComponentRegistry, RegisterAllComponents
└── component_layout.hpp      # DropMismatchedComponentTypes
engine/core/src/ecs/
└── component_registry.cpp
engine/scene/src/
├── native_component.hpp      # native table, NOX_ENGINE_COMPONENT
└── components/               # transform, mesh, material, rigidbody, camera, debug_showcase
editor/src/
├── component_edit.cpp/.hpp
└── component_extensions.cpp/.hpp
game/src/components/
└── health.hpp                # game.Health (first game component)
tests/core/
└── test_reflection.cpp
tests/modules/
└── test_scene_components.cpp
tests/systems/
├── test_scene_serializer_components.cpp
└── test_component_edit.cpp
```

**Milestone:** every engine component is described by reflection, scenes save as `.noxscene` v2 and v1 files still load, the Inspector has no per-component code, and `game.Health` works end to end — Inspector, save/load, play mode and hot reload — without an engine change. ✅

- [x] Completion recorded: **Phase 17 complete on 2026-10-05**. Adding a component is one header with one macro, for game components (`game/src/components/`) and engine components (`engine/scene/src/components/`) alike. Test count: 635 in `engine.tests` + 19 in `engine.soak` = 654 total (up from 549).

---

## Phase 18 — Content Browser

**Goal:** an Unreal-style Content Browser next to the existing Assets panel: browse the asset folders as a tree and a tile grid, manage files and folders (create, rename, move, delete, import), and drag assets onto Inspector fields, into the Scene view and onto Scene Tree entities. The Assets panel stays as it is (the flat list, Recook All, Clean Orphaned Files, watcher warnings).

**Out of scope (later phases):** rendered thumbnails (the first version shows a type icon and the file name; thumbnails come later through the render-view path), and materials as assets (they stay in each scene's `materials` table, edited in the Materials panel — "materials as assets" is its own roadmap item, Phase 17's Decision C option C2).

### Decisions

1. **What the browser shows.** The tree under `NOX_ASSET_SOURCE_DIR` (`game/assets`): folders, meshes (`.obj`), textures (`.png`) and scenes (`.noxscene`). `.meta` files and cooked output are never shown — a `.meta` always travels with its source. Unknown file types are hidden.
2. **One writer for the source tree.** Every file operation goes through `AssetWatcher`'s request queue and runs on the watcher thread, like `RequestMove` already does (Decision 7 of the asset pipeline). The browser never touches the disk itself; it queues a request and updates from the watcher's events. New requests: `RequestDelete`, `RequestCreateFolder`, `RequestImport` (copy in), and folder moves (one request that moves every source + `.meta` under it). Failures are logged and reported as an Error toast.
3. **Identity survives everything but delete.** Rename and move keep the `.meta`, so the UUID — and every reference in every scene — is unchanged. The browser can say so in its confirmations.
4. **Delete goes to the Recycle Bin.** There is no undo system, so delete is recoverable outside the editor: the source and its `.meta` (and, for a folder, everything in it) are sent to the Windows Recycle Bin (`IFileOperation` with `FOFX_RECYCLEONDELETE`). The confirmation lists what will go and how many entities in the **open scene** reference each asset (other scene files are not scanned). Deleted assets that are still referenced show the existing "no longer exists" warnings.
5. **Import by drag from Explorer.** Dropping `.obj` / `.png` files from Windows Explorer onto the browser copies them into the folder being shown (Windows `WM_DROPFILES` on the editor window, routed to the browser when it's hovered). A name clash gets a suffix (`crate (1).obj`); the watcher then creates the `.meta` and cooks as usual. Other file types are refused with a toast.
6. **Scenes are managed here too.** Scene files appear in the grid; double-click opens one (through the same unsaved-changes prompt as the Assets panel), *New Scene* creates an empty one in the current folder, and rename / move / delete work like any asset. The open scene can't be deleted (stop or switch first); renaming it updates the document's path.
7. **Drag-and-drop payloads.** An ImGui payload `NOX_ASSETS` carries the dragged assets' IDs and types (multi-select drags several). Drop rules:
- **Inspector `AssetID` field** → accepted only if exactly one asset of the field's `AssetKind` (`.Asset(AssetType::Mesh)`) is dragged; otherwise the field shows the drop as refused. Goes through `ComponentEdit::Commit` like any edit.
- **Scene view** → each mesh creates an entity: named after the file, `nox.Mesh` set, no material; placed where the cursor ray hits the scene (`Picking::PickEntity`, hit point = origin + direction × distance), else on the ground plane y = 0, else 10 m in front of the camera. Several meshes are placed side by side. The new entities are selected. Not while playing.
- **Scene Tree entity** → a mesh is assigned to that entity (adds `nox.Mesh` if missing). Other asset types are refused.
- **Browser folder (tree or tile)** → move there.
- Scenes can't be dropped onto the scene view or fields.
8. **Selection.** Click selects, Ctrl+click toggles, Shift+click selects a range in the grid's order. Actions and drags apply to the whole selection.

### Layout

```
┌ Content Browser ──────────────────────────────────────────────────────┐
│ [+ New ▾] [Import…]   game/assets ▸ meshes ▸ props      [🔍 search  ] │
├──────────────┬────────────────────────────────────────────────────────┤
│ ▾ assets     │  ┌────┐  ┌────┐  ┌────┐  ┌────┐                        │
│   ▸ meshes   │  │ 📁 │  │ ▲  │  │ ▲  │  │ 🖼 │                        │
│   ▸ textures │  └────┘  └────┘  └────┘  └────┘                        │
│   ▸ scenes   │  props    crate   barrel   wood                         │
│              │                                                        │
├──────────────┴────────────────────────────────────────────────────────┤
│ 3 items · 1 selected                                   tile size ━━●━ │
└───────────────────────────────────────────────────────────────────────┘
```

- **Left:** folder tree (drop target for moves; right-click: New Folder, Rename, Delete, Reveal in Explorer).
- **Top:** *New* menu (Folder, Scene), *Import…* (file dialog, same copy-in as the Explorer drop), clickable breadcrumb path, search (filters the current folder and below by name, case-insensitive).
- **Grid:** tiles with a per-type icon and the file name; folders first, then by name. Double-click: folder → enter, scene → open, mesh/texture → select it in the Assets panel. Right-click: Rename (inline), Delete, Copy UUID, Reveal in Explorer, Show in Assets panel. F2 renames, Delete deletes, Backspace goes up a folder.
- **Bottom:** item / selection count and a tile-size slider (remembered in the editor's `imgui.ini`-side settings).

### Steps

**Step 1 — Watcher requests** ✅
- [x] `RequestDelete(paths)` → Recycle Bin, source + `.meta`, folders recursively (`editor/src/recycle_bin.cpp/.hpp`, `IFileOperation`; replaceable through `AssetWatcher::SetDeleteFunction` — the tests delete permanently)
- [x] `RequestCreateFolder(path)`, folder moves through `RequestMove` (a folder source moves everything under it with its `.meta` files; a case-only rename is allowed; a move into itself is refused)
- [x] `RequestImport(externalPaths, targetFolder)` → copy with name-clash suffixes; refuses unknown extensions; an external `.meta` is never copied (every import is a new UUID)
- [x] Scene files (`.noxscene`) are managed files too: `RequestMove` / `RequestDelete` accept them (no `.meta`, no asset events)
- [x] All four requests share one queue and run in request order (create a folder, then move into it)
- [x] Each completed request is visible as normal watcher events, plus one `EVENT_ASSET_FILE_OP` (`EVENT_ID(21)`, `AssetFileOpEvent { op, succeeded, path, reason }`) per path, success or failure — the only event for folders and scenes, which the browser uses to refresh; the editor turns failures into an Error toast
- [x] Tests (`tests/assets/test_asset_watcher.cpp`): each request on a temp source tree, folder move keeps every UUID, refusals (unsafe paths, existing target, unknown type, move into itself), name-clash suffixes, request order, scene files, a failing delete

**Step 2 — Browser model (no ImGui)** ✅
- [x] `editor/src/content_browser_model.cpp/.hpp`: folder tree and folder contents from the AssetDatabase plus scene files, current folder, breadcrumb, search filter, sort order, selection (click / Ctrl / Shift)
  - Folders and scenes come from `ListSourceTree(root)`, a read-only walk (the scanner tracks neither); `Rebuild(database, listing)` takes both, so the model itself never touches the disk. The panel rebuilds on asset events and `EVENT_ASSET_FILE_OP`.
  - Current folder and selection are kept by path across a `Rebuild`; a vanished folder falls back to its nearest surviving parent, vanished tiles leave the selection.
  - Folder lookups are case-insensitive, like the file system. Search covers the current folder and below (not the folder itself) and matches folders too. Entering a folder clears search and selection; `GoUp` selects the folder it came out of.
  - Ctrl+click moves the Shift anchor (as in Explorer); Ctrl+Shift adds a range.
  - `AssetsUnder(paths)` / `ScenesUnder(paths)`: what a delete of the selection would remove.
- [x] Reference counting in the open scene for a set of asset IDs (for the delete confirmation): `CountEntityReferences(scene, materials, ids)` — generic over every reflected `AssetID` field (engine and game components) plus each entity's material texture (fields flagged `.Material()`); one count per entity per ID
- [x] Tests (`tests/systems/test_content_browser_model.cpp`)

**Step 3 — The panel** ✅
- [x] `editor/src/panels/content_browser_panel.cpp/.hpp`: layout above, type icons (ImGui-drawn shapes for now, no icon assets yet), inline rename, context menus, keyboard shortcuts, confirmations, New Folder / New Scene, opening scenes
  - Rebuilds the model in `Tick` when an asset event or `EVENT_ASSET_FILE_OP` arrived, and every 2 s as a fallback (folders and scenes made in Explorer send no event). Navigation is applied after the frame's item loops, so the tile list never changes under a loop.
  - Inline rename edits the tile name (a file's stem; the extension is kept) through `ContentBrowserModel::RenameTarget`; Enter or clicking away commits, Escape cancels. A refused name is a Warning toast (*Rename refused*). New Folder / New Scene pick a free name (`UniquePath`) and start renaming the new tile when it appears.
  - New Scene goes through the watcher like every other write: new `AssetWatcher::RequestCreateScene(path)` (`AssetFileOp::CreateScene`) writes the smallest file the serializer accepts (header + empty `materials` / `entities`).
  - The open scene: delete is refused in the confirmation (also when it is inside a selected folder). A rename or move of it — or of a folder containing it — is remembered until its `EVENT_ASSET_FILE_OP` succeeds, then `onSceneFileMoved` → new `SceneDocument::SetPath`, which keeps the unsaved state. Path helpers: `RelativeToRoot`, `RemapMovedPath`.
  - Delete confirmation: the selected items (folders with their asset / scene counts), then every asset still referenced in the open scene with its entity count.
  - Double-clicking a mesh or texture calls the new `AssetsPanel::RevealAsset` (focus, highlight, scroll, filter cleared).
  - Tile size is saved in `imgui.ini` under `[NoxContentBrowser][Settings]` through an `ImGuiSettingsHandler`.
- [x] Window menu entry; open by default, docked as a tab **next to the Console** in the bottom strip (changed from "next to the Assets panel": that column is 20% wide, too narrow for a tree + grid)
- [x] Tests: `RenameTarget`, `UniquePath`, `RelativeToRoot`, `RemapMovedPath` (`test_content_browser_model.cpp`), `RequestCreateScene` incl. loading the result (`test_asset_watcher.cpp`), `SetPath` (`test_scene_document.cpp`)

**Step 4 — Drag and drop**
- [ ] `NOX_ASSETS` payload from tiles; drop onto browser folders (move)
- [ ] Drop onto Inspector `AssetID` fields, type-checked by `AssetKind`
- [ ] Drop onto the Scene view (create entities at the hit point) and onto Scene Tree entities (assign mesh)
- [ ] Tests for the pure parts: placement (hit / ground plane / fallback) and the field type check

**Step 5 — Import from Explorer**
- [ ] `WM_DROPFILES` on the editor window → the browser's current folder when hovered; *Import…* file dialog

**Milestone:** assets and scenes are browsed, organised and imported in the Content Browser; meshes are dragged into the scene, onto entities and onto fields; nothing is lost by a delete (Recycle Bin) and no rename or move breaks a reference.

---

## Editor UI — Theme & Notifications

The editor's look and its user-facing feedback live in two small files. Every new editor feature should follow the rules below — **when adding a feature, decide which of its outcomes need a toast** (see the checklist at the end).

### Theme (`editor/src/editor_theme.cpp/.hpp`)

`nox::editor::ApplyEditorTheme(dpiScale)` is called once in `EditorUI::Init`, after `ImGui::CreateContext()` and before the font atlas is built. It:

- Loads **Segoe UI 16 px** as the default font and **Segoe UI Bold 20 px** as the title font (`GetTitleFont()`, may be `nullptr` → fall back to the default font).
- Applies the metrics (padding, rounding, borders) and the colour palette: neutral dark greys in five layers (`bg0`–`bg4`) with a single blue accent.
- Scales everything by the monitor's DPI (`ImGui_ImplWin32_GetDpiScaleForHwnd`); `GetDpiScale()` returns it for hand-sized UI.

Rules:
- **Don't hard-code colours in panels.** Use the style colours (`ImGui::GetStyleColorVec4`) so a theme change reaches every panel. Status colours (green/amber/red) are the one exception and should match the toast colours below.
- **Multiply hand-picked pixel sizes by `GetDpiScale()`.** Values from `ImGui::GetStyle()` are already scaled.
- A new font is added in `LoadFonts` only; the first font added stays the UI default.

### Notifications (`editor/src/notifications.cpp/.hpp`)

`EditorUI::notifications` is a public `Notifications` instance drawn last in `EditorUI::BeginFrame`, so toasts sit above every panel. Anything that can reach the `EditorUI` pushes a toast with one call:

```cpp
ui.notifications.Push(ToastType::Error, "Cook failed", "meshes/rock.obj - see the Console");
```

**Main thread only**, like ImGui and the `EventBus`. Work on other threads (watcher, scripting) reports through a queued event or a main-thread callback, and the toast is pushed there.

Behaviour:

| | Info | Success | Warning | Error |
|---|---|---|---|---|
| Colour (stripe + title) | accent blue | green | amber | red |
| Lifetime | 3.5 s | 3.5 s | 6 s | 8 s |

- Stack bottom-right, newest at the bottom, max 5 (oldest dropped).
- An identical toast (same type, title and message) pushed while the last one is visible merges into it with a counter (`Asset updated  x3`) — bursts don't flood the screen.
- Hover pauses the timer, click dismisses.
- **Debug > Test Toasts** shows every type, layout edge case, merge/overflow behaviour and a look-alike of every real notification. Add a look-alike there for each new notification.

### When to toast

Toasts are for outcomes the user **can't see otherwise** — things that happen in the background, or results that aren't visible on screen. The Console keeps the full log; a toast is the short headline.

- **Always toast errors and warnings** that mean something failed or a feature is silently off.
- **Toast success/info only** for background work (cooks, reloads, file changes) or to confirm something invisible (a file was written).
- **Don't toast** what the user just did and can see (selection, gizmo edits, inspector tweaks, Play/Stop), or per-item startup work (summaries only).
- **Title** is the headline (`"Scene saved"`, `"Cook failed"`); **message** is the detail — a file name, a reason, and what to do next if there's something to do.
- Keep the `Log::` call too: the toast complements the Console, it doesn't replace it.

### Current notifications

| Source | Type | Title | Wired in |
|---|---|---|---|
| File > New | Info | New scene | `EditorUI::PerformSceneAction` |
| Open (dialog / Assets panel) | Success / Error | Scene loaded / Load failed | `EditorUI::NotifySceneOpened` |
| Open, scene references deleted assets | Warning | Missing assets | `EditorUI::ReportMissingAssets` (also the startup scene, from `main.cpp`) |
| Save / Save As | Success / Error | Scene saved / Save failed | `EditorUI::Save` / `SaveAs` |
| Default scene fails at startup | Warning | Default scene not loaded | `main.cpp` |
| `EVENT_ASSET_UPDATED` | Info | Asset updated | `EditorUI::OnAssetUpdated` |
| `EVENT_ASSET_ADDED` | Info | Asset added | `EditorUI::OnAssetAdded` |
| `EVENT_ASSET_REMOVED` | Warning | Asset removed | `EditorUI::OnAssetRemoved` |
| `EVENT_ASSET_MOVED` | Info | Asset moved | `EditorUI::OnAssetMoved` |
| `EVENT_ASSET_COOK_FAILED` | Error | Cook failed | `EditorUI::OnAssetCookFailed` |
| `EVENT_ASSET_FILE_OP` (failures only) | Error | Move / Delete / Create folder / Import / Create scene failed | `EditorUI::OnAssetFileOp` |
| Content Browser rename with an invalid or taken name | Warning | Rename refused | `ContentBrowserPanel::onRefused` → `EditorUI::Init` |
| `game.dll` first load | Success / Error | Game module loaded / not loaded | `main.cpp` (`LoadGame` result) |
| `game.dll` hot reload | Success | Game module reloaded | `IScripting::SetReloadCallback` → `EditorUI::OnGameReloaded` |
| `game.dll` reload gives up / new game won't start | Error | Game module reload failed | `IScripting::SetReloadFailedCallback` → `EditorUI::OnGameReloadFailed` |
| Asset scan / watcher / pipeline fails at startup | Error / Warning | Asset scan failed, Asset hot-reload unavailable, Asset pipeline not started | `EditorUI::Init` |

Interface additions made for these:
- `EVENT_ASSET_COOK_FAILED` (`EVENT_ID(20)`) + `AssetCookFailedEvent { id, type, sourcePath }` in `asset_events.hpp`, sent from `AssetWatcher::TryCook` once per failure (the watcher only retries after the source or `.meta` changes).
- `EVENT_ASSET_FILE_OP` (`EVENT_ID(21)`) + `AssetFileOpEvent { op, succeeded, path, reason }` in `asset_events.hpp`, sent from `AssetWatcher::ReportFileOp` once per path of every Content Browser file request (Phase 18).
- `AssetRemovedEvent` carries the last known `sourcePath` (the database has already dropped the record by the time subscribers run).
- `IScripting::SetReloadFailedCallback(ReloadFailedCallback, void*)` — `void(*)(void* userData, const char* reason)`, fired on the main thread. `SetReloadCallback` still only fires on successful *re*loads, not the first `LoadGame`.

### Checklist for new features

When adding an editor feature, a module, or an asset/event type:

1. List its failure modes. Each one the user wouldn't notice on screen gets a **Warning** or **Error** toast with a reason and, if possible, the fix.
2. If it does work in the background or writes to disk, add a **Success/Info** toast for the result — unless it can fire in bursts, in which case rely on merging or push one summary.
3. Work off the main thread reports through a queued event or main-thread callback; the toast is pushed there.
4. Add a look-alike to **Debug > Test Toasts > Editor Events**.
5. Add a row to the *Current notifications* table above.
6. Use theme colours and `GetDpiScale()` for any new UI.

---

## Asset Pipeline Architecture

> **Updated by Phase 13:** cooked files are now named `<uuid>.noxmesh` / `<uuid>.noxtex`, each source has a committed `.meta` holding its permanent `AssetID`, both headers carry that ID (32 bytes, `NOX_MESH_VERSION` 3, `NOX_TEX_VERSION` 2), registries and events use `AssetID` instead of paths, and the watcher is built on `AssetScanner` with `UPDATED` / `ADDED` / `REMOVED` / `MOVED` events. The sections below describe the Phase 10 design and are kept for history; see Phase 13 for the current pipeline.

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

**Milestone:** ✅ The cube and floor display separate textures. The Inspector lists all loaded textures. Untextured meshes fall back to white. Dropping a new image into `game/assets/` cooks and hot-reloads it within one second.# 3D Game Engine — Architecture & Setup Guide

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
14. [Phase 13 — Asset Database & UUIDs](#phase-13--asset-database--uuids)
15. [Phase 14 — Scene Serialization & Play Mode](#phase-14--scene-serialization--play-mode)
16. [Phase 15 — Scene View Tools ✅](#phase-15--scene-view-tools-)
17. [Roadmap](#roadmap)
18. [Phase 16 — Static Analysis in CI](#phase-16--static-analysis-in-ci)
19. [Phase 17 — Component System & Reflection ✅](#phase-17--component-system--reflection-)
20. [Phase 18 — Content Browser](#phase-18--content-browser)
21. [Editor UI — Theme & Notifications](#editor-ui--theme--notifications)
22. [Asset Pipeline Architecture](#asset-pipeline-architecture)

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
    ├── engine.debugdraw.dll  (collider overlays, immediate-mode debug shapes — optional)
    │
    ├── engine.platform.dll   (window, input, file I/O)
    └── game.dll              (gameplay code — hot-reloadable)
```

> **Note:** `engine.core` (ECS, allocators, event bus) is intentionally **not** a DLL. Its primitives are low-level enough that a DLL boundary adds overhead with no benefit — `engine.core.objects` is always linked as an OBJECT library directly into targets that need it.

All pure abstract interface headers live in `/shared/include` and are shared across every module with no DLL of their own.

**Logging** is cross-cutting rather than a module. `shared/include/log.hpp` is header-only (`Log::Debug/Info/Warning/Error` with `std::format` syntax), so every module — including hot-reloaded `game.dll` — can use it without a link dependency. It writes tagged lines (`[INFO] `, `[WARN] `, …) to stdout. In the editor, `LogCapture` tees stdout/stderr into a queue that the Console panel drains every frame and uses the tag to set each line's level; untagged `printf` output falls back to keyword classification.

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
| **engine.debugdraw** | `.dll` | Physics collider overlay (via `IPhysics::GetDebugBodies`) and an immediate-mode debug-shape API (lines, boxes, spheres, capsules, labels, timed shapes) drawn through `IRenderer::DrawDebugLines`. Optional — the editor and game run without it |
| **engine.platform** | `.dll` | Window creation, input, file I/O — wraps Win32 |
| **editor** | `.exe` | Viewport, dockable panels (Scene Tree, Inspector, Materials, Assets, Console, Performance), asset watcher, log capture |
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
│   └── include/                # Headers shared across DLLs — interfaces + header-only utilities
│       ├── i_module.hpp
│       ├── i_platform.hpp
│       ├── i_renderer.hpp
│       ├── i_scene.hpp
│       ├── i_physics.hpp
│       ├── i_audio.hpp
│       ├── i_game_module.hpp
│       ├── i_scripting.hpp
│       ├── i_debug_draw.hpp        # IDebugDraw, DebugDrawSettings, DebugDrawOptions
│       ├── reflection.hpp          # Phase 17: ComponentInfo, FieldInfo, NOX_COMPONENT / NOX_META
│       ├── component_registry.hpp  # ComponentRegistry, RegisterAllComponents
│       ├── component_layout.hpp    # DropMismatchedComponentTypes (reload safety net)
│       ├── game_context.hpp        # POD of interface pointers passed to IGameModule::Init
│       ├── module_loader.hpp       # ScopedModule<T> RAII DLL loader
│       ├── log.hpp                 # Header-only leveled logging (Log::Info, …)
│       ├── math.hpp
│       ├── camera_math.hpp
│       ├── types.hpp               # EntityId, Vec3, Mat4, Vertex, MeshHandle, …
│       ├── event_bus.hpp
│       ├── event_queue.hpp
│       ├── event_payload.hpp
│       ├── file_utils.hpp
│       ├── asset_id.hpp            # UUID-based AssetID
│       ├── asset_meta.hpp          # .meta sidecar files
│       ├── asset_events.hpp
│       ├── nox_mesh.hpp            # Cooked binary formats
│       ├── nox_tex.hpp
│       ├── nox_scene.hpp
│       ├── resource_registry.hpp   # ResourceRegistry<K, Traits> template
│       ├── mesh_registry.hpp       # using MeshRegistry = ResourceRegistry<AssetID, MeshTraits>
│       ├── texture_registry.hpp    # using TextureRegistry = ResourceRegistry<AssetID, TextureTraits>
│       ├── material_registry.hpp
│       ├── mesh_loader.hpp
│       ├── texture_loader.hpp
│       ├── render_system.hpp
│       ├── physics_sync.hpp
│       ├── scene_assets.hpp
│       └── scene_serializer.hpp    # JSON scene save/load
│
├── engine/
│   ├── core/
│   │   ├── CMakeLists.txt
│   │   └── src/
│   │       ├── assets/             # asset_id.cpp
│   │       ├── ecs/                # registry.cpp/.hpp
│   │       ├── events/             # event_bus.cpp
│   │       ├── io/                 # file_utils.cpp
│   │       ├── memory/             # linear_allocator, pool_allocator
│   │       ├── resources/          # mesh/texture/material registries + loaders
│   │       └── systems/            # render_system, physics_sync, scene_assets, scene_serializer
│   ├── renderer/
│   │   └── src/
│   │       ├── d3d12_renderer.cpp/.hpp   # Multi-view (RenderView, MAX_VIEWS = 4)
│   │       └── shaders/
│   │           └── mesh_shader.hlsl
│   ├── scene/
│   │   ├── CMakeLists.txt          # generates the include-every-component .cpp
│   │   └── src/
│   │       ├── scene_manager.cpp/.hpp
│   │       ├── native_component.hpp      # native table, NOX_ENGINE_COMPONENT
│   │       └── components/               # one header per engine component (nox.*)
│   │           ├── transform.hpp, mesh.hpp, material.hpp
│   │           └── rigidbody.hpp, camera.hpp, debug_showcase.hpp
│   ├── physics/
│   │   └── src/physics_module.cpp/.hpp, jolt_config.hpp
│   ├── audio/
│   │   └── src/audio_module.cpp/.hpp, miniaudio_config.hpp
│   ├── scripting/
│   │   └── src/scripting_module.cpp/.hpp   # game.dll hot-reload (stage → swap)
│   ├── debugdraw/
│   │   └── src/debug_draw_module.cpp/.hpp
│   └── platform/
│       └── src/
│           └── win32_platform.cpp
│
├── editor/
│   ├── CMakeLists.txt
│   └── src/
│       ├── main.cpp                    # EditorApp — owns module lifetime, main loop
│       ├── editor_camera.cpp/.hpp      # Free-fly WASD+mouse camera
│       ├── editor_ui.cpp/.hpp          # Dockspace, Window/Debug menus, panel loop
│       ├── editor_theme.cpp/.hpp       # Fonts, colours, metrics, DPI scale
│       ├── notifications.cpp/.hpp      # Toasts in the bottom-right corner
│       ├── asset_watcher.cpp/.hpp      # Background cook + hot-reload events
│       ├── asset_database.cpp/.hpp     # AssetID ↔ path lookup for the editor
│       ├── asset_reloader.cpp/.hpp     # Applies hot-reload events to live registries
│       ├── log_capture.cpp/.hpp        # Tees stdout/stderr into the Console panel
│       ├── crash_handler.cpp/.hpp
│       ├── mouse_capture.cpp/.hpp
│       ├── picking.cpp/.hpp            # Ray-vs-AABB entity picking
│       ├── scene_gizmo.cpp/.hpp        # ImGuizmo wrapper (left-handed view fix)
│       ├── selection_outline.cpp/.hpp  # Mask + edge selection outline
│       ├── play_controller.cpp/.hpp    # Play/Stop via serializer snapshot
│       ├── scene_document.cpp/.hpp     # Open scene file, dirty state, save/load
│       ├── scene_edit.cpp/.hpp         # Editor-side scene mutations
│       ├── component_edit.cpp/.hpp     # Inspector edit logic: Add Component list, validated Commit
│       ├── component_extensions.cpp/.hpp # Per-component editor hooks (required, onEdited, drawAfter, …)
│       ├── debug_showcase.cpp/.hpp     # Debug-draw showcase scene
│       └── panels/
│           ├── i_panel.hpp                 # Base class: name, open flag, Tick/Draw
│           ├── panel_utils.hpp             # Shared ImGui helpers (tint pack/unpack, FileName)
│           ├── scene_tree_panel.cpp/.hpp
│           ├── inspector_panel.cpp/.hpp    # Transform + per-entity material/tint
│           ├── materials_panel.cpp/.hpp    # Shared material library (closed by default)
│           ├── scene_view_panel.cpp/.hpp   # Editor camera view (was viewport_panel)
│           ├── game_view_panel.cpp/.hpp    # Game camera view
│           ├── play_toolbar.hpp
│           ├── performance_panel.cpp/.hpp
│           ├── assets_panel.cpp/.hpp
│           └── console_panel.cpp/.hpp
│
├── game/
│   ├── CMakeLists.txt
│   └── src/
│       ├── game_module.cpp/.hpp
│       └── components/             # one header per game component (game.*), compiled automatically
│           └── health.hpp
│
├── tools/
│   └── cooker/
│       ├── CMakeLists.txt          # engine.cooker.objects OBJECT lib + engine.cooker CLI
│       └── src/
│           ├── main.cpp
│           ├── cooker.cpp/.hpp
│           ├── asset_scanner.cpp/.hpp  # UUID assignment, duplicate resolution
│           ├── asset_meta.cpp
│           ├── obj_parser.cpp/.hpp
│           └── stb_impl.cpp
│
├── sandbox/                    # ⚠️ DROPPED — removed from the build in `0b795ac`; files still on
│   ├── CMakeLists.txt          #   disk untracked. Not migrated — physically delete when cleaning up.
│   └── src/
│       └── main.cpp
│
├── tests/                      # grouped by what they test (2026-09-28)
│   ├── CMakeLists.txt
│   ├── main.cpp                # doctest entry point, shared by all three targets
│   ├── support/                # shared helpers — headers only
│   │   ├── stub_renderer.hpp   #   RecordingRenderer: the one IRenderer fake
│   │   ├── cooked_files.hpp    #   write minimal cooked files for registry tests
│   │   ├── test_files.hpp
│   │   ├── test_file_io.hpp
│   │   └── test_paths.hpp
│   ├── core/                   # allocators, ECS registry, events, math, log, file utils, reflection
│   ├── modules/                # renderer, scene, scripting, physics (+ baseline), audio
│   ├── resources/              # loaders; mesh / texture / material / resource registries
│   ├── assets/                 # OBJ import + handedness, winding, cooker, cooked formats,
│   │                           #   AssetID, .meta, scanner, watcher
│   ├── systems/                # serializer, render system, physics sync, asset reloader,
│   │                           #   play controller, scene document, scene edit,
│   │                           #   picking, selection outline
│   └── soak/                   # engine.soak: DLL lifetime, integrated, hot-reload race,
│                               #   asset identity, scene
│
├── documentation/
│   ├── engine_design.md
│   ├── command_cheat_sheet.md
│   └── code_analysis_*.md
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
# add_subdirectory(sandbox)    ← removed in `0b795ac`; sandbox was dropped, not migrated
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
# tests/CMakeLists.txt (abbreviated — the real file lists every source)
add_executable(engine.tests)
target_sources(engine.tests PRIVATE
        main.cpp
        core/test_linear_allocator.cpp      # … one line per test file, grouped
        modules/test_scene.cpp              #     by folder with a comment each
        resources/test_mesh_registry.cpp
        assets/test_asset_scanner.cpp
        systems/test_scene_serializer.cpp
        # editor sources under test
        "${CMAKE_SOURCE_DIR}/editor/src/asset_watcher.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/play_controller.cpp"
)
target_include_directories(engine.tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"       # #include "support/stub_renderer.hpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        "${CMAKE_SOURCE_DIR}/editor/src")
target_link_libraries(engine.tests PRIVATE
        engine.core.objects engine.scene.objects engine.cooker.objects engine.systems.objects
        doctest::doctest psapi)

add_executable(engine.soak)
target_sources(engine.soak PRIVATE main.cpp soak/test_soak.cpp soak/test_integrated_soak.cpp
        soak/test_hotreload_race.cpp soak/test_asset_soak.cpp soak/test_scene_soak.cpp
        # + the editor sources the asset and scene soaks drive)
        target_link_libraries(engine.soak PRIVATE
        engine.core.objects engine.scene.objects engine.cooker.objects engine.systems.objects
        doctest::doctest psapi)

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

**Milestone:** Physics simulation running with Jolt, 3D audio via miniaudio. ✅ *(Test count as of Phase 8: 158 in `engine.tests`, 166 total. Current count after Phase 17, 2026-10-05: 635 in `engine.tests` + 19 in `engine.soak` = 654 total.)*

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

Sixth code analysis run on 2026-09-25 at commit `4692a50` (14 commits, +3,147/−991 lines across 55 files since `fa5d8f5`). This cycle added `engine.debugdraw.dll`, leveled logging (`Log` / `LogCapture` / Console panel) and `IPhysics` debug readback (`GetDebugBodies`, `DebugBodyInfo`, `MotionType`). The review's findings and their fixes are recorded directly below; older items follow unchanged, with open ones carried forward. Earlier history: fifth review 2026-09-18 at `fa5d8f5`, fourth review 2026-07-13.

Test count after these fixes: 286 in `engine.tests` + 14 in `engine.soak` = 300 total. *(Current count: see the Phase 8 milestone line — 654 total after Phase 17.)*

---

### 2026-09-25 review fixes ✅

All done before starting Phase 13. Every item compiles, `engine.tests` passes, and each was verified in the editor.

- [x] **W1 — Phase 12 material rendering had regressed.** `game_module.cpp` and `inspector_panel.cpp` had both rolled back to their Phase 11 versions (the headers and every engine-side Phase 12 piece survived, so it compiled and every test passed). Restored: `GameModule::Init` creates the `Checker` and `Grid` materials and assigns them; `Update` draws through `ResolveEntityMaterial` (`MaterialRegistry::Resolve` + `CombineTint`); `Shutdown` destroys only the materials it created. The review's claim that the inspector picker "still exists" was wrong — it had to be rewritten too.
  - *Temporary:* `TextureRegistry::FlushPending` gives a hot-reloaded texture a **new** handle, so a `MaterialAsset` holding the old one would render white. `GameModule::SyncMaterialTextures` patches every material still pointing at an old handle. Removed in Phase 14, when `MaterialAsset` stores an `AssetID`.
  - *Fixed later (2026-09-27):* the first version remapped one texture at a time. Because the renderer **reuses freed slots**, one texture's new handle can equal another's old handle (seen in practice: grid's new handle was checkerboard's old one), so a sequential remap could move a material twice. It now collects every change first and applies them in one pass against the old handles. Lesson for Phase 14: a stored GPU handle is unsafe as soon as slots are reused.
  - *Lesson:* nothing tests the `game.dll` draw path, which is why the regression was invisible. Phase 14's recording `IRenderer` fake (`test_render_system.cpp`) closes that gap.
- [x] **W2 — Dead `DrawDebugBox` removed** from `IRenderer`, `D3D12Renderer` and the three `StubRenderer`s (`test_mesh_registry.cpp`, `test_mesh_loader.cpp`, `test_cooker.cpp`), along with its leftover `printf` counter and the unit-cube VB/IB it alone used. `m_debugPSO` (depth off) stays — `DrawDebugLines(..., depthTest = false)` uses it. Third time all stubs needed the same edit; merge them into one shared stub when Phase 14 adds the recording fake.
- [x] **Shader compile flags** — one `kShaderCompileFlags` constant at the top of `d3d12_renderer.cpp`, used by all four `D3DCompile*` calls: `D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION` under `_DEBUG`, `D3DCOMPILE_OPTIMIZATION_LEVEL3` otherwise. Previously the mesh shader was always unoptimised and the debug-line shader never had debug info. Closes the long-standing Housekeeping item (flags part only — see below).
- [x] **W3 — Job-system thread count** (`physics_module.cpp`, `PhysicsModule::Init`): `hardwareThreads == 0 ? 1 : hardwareThreads - 1`. The review's suggested `std::max(1u, hardware_concurrency() - 1)` would not have worked: the unsigned `0u - 1` wraps to `UINT_MAX` before `max` runs.
- [x] **W4 — Degree/radian constants**: the four local copies in `physics_module.cpp` replaced with `Math::TO_RAD` / `Math::TO_DEG`. Verified bit-identical as `float`, so the physics baseline is unaffected.
- [x] **Startup cook order** *(found while verifying a fresh Release build)*: `game.dll` was loaded before `ui.Init`, which is where `AssetWatcher::Init` synchronously cooks missing assets. On a fresh build directory every asset failed to load, and because registries don't retry failed loads the scene stayed empty for the whole session. `LoadGame` now runs at the end of `InitGraphics`, after `ui.Init` (commented in `main.cpp`). The underlying "no retry" weakness is scheduled in Phase 13 Step 4.
- [x] **Documentation drift** — `engine.debugdraw`, logging, the editor panels and the test list/count added to this document.

**Editor changes made alongside the fixes:**
- [x] **Debug → Show Debug Drawing** (2026-09-28): a master switch (`DebugDrawSettings::enabled`) above the per-category toggles. Off hides the physics overlay, custom shapes and labels; the category toggles are greyed out but keep their state, and queued timed shapes keep ageing so they still expire on schedule.
- [x] **Source assets live in `game/assets/`** (2026-09-28), not `editor/assets/`: they are the game's content. The runtime only ever reads cooked files (`bin/assets/<uuid>.*`), so a future standalone game executable needs a build step that cooks `game/assets` into its `bin/assets` (`engine.cooker.exe --all`). The editor's `POST_BUILD` copy of the source folder into `bin/editor/assets` was removed — nothing read it. All assets kept their UUIDs through the move, because the `.meta` files moved with them.
- [x] **Materials panel** — the shared material library moved out of the Inspector into `MaterialsPanel` (create, rename, texture, base tint, delete). Closed by default; docked as a tab next to Assets. The Inspector keeps the per-entity material picker and tint override.
- [x] **All panels can be closed and reopened** — `IPanel` is now a small base class owning the panel's name and open flag. Every panel calls `ImGui::Begin(GetName(), OpenFlag())`; the Window menu is generated from the panel list; `EditorUI` calls `Draw()` only on open panels and a new `Tick()` on every panel every frame (the Console drains `LogCapture` there so nothing is lost while it's closed). The dockspace layout uses `GetName()` so each title is defined once. `IPanel` now holds state, so a rename to `EditorPanel` would suit the `I` prefix convention better.
- [x] **`panel_utils.hpp`** — header-only, editor-private ImGui helpers shared by the Inspector and Materials panel (`UnpackTint` / `PackTint` using ImGui's rounding converters, `FileName`).
- [x] ImGui ID conflict in the Inspector: the "Material" header and combo shared a label; the combo is now `"Material##picker"`.

**Found while verifying the fixes (2026-09-27):**
- [x] **Asset hot-reload never worked since the queue-and-drain change.** `EditorUI::m_eventBus` was never assigned, and `EventQueue::FlushTo` silently discards events when the bus is null, so no `AssetUpdatedEvent` ever reached a registry. `EditorUI::Init` now stores the bus and warns when the watcher can't start. `AssetWatcher::Init` ignoring its `eventBus` parameter is what made the mistake easy — Phase 13 Step 3b removes that parameter.
- [x] **Textures rendered mirrored.** `cube.obj` / `floor.obj` were authored with left-handed UVs (and the floor also wound against its normal). The assets were corrected, and the OBJ importer now detects handedness itself: an area-weighted vote over every triangle's UV frame (U × V against the normal). Winding-vs-normal can't detect handedness, because a mirror flips positions and normals together. A left-handed file is converted by negating Z and reversing every triangle; any triangle still wound against its normals gets the old per-triangle fix and a warning. `ObjParser::Parse(path, ObjHandedness)` can force a convention (the hook for a future `.meta` import setting). Tests: `test_obj_handedness.cpp` uses the original files as fixtures and checks they cook to the same mesh as the corrected ones.

**Carried from the review, not done here:**
- [ ] **Static analysis in CI** — still the top stability item (Priority 5). → Scheduled as [Phase 16](#phase-16--static-analysis-in-ci).
- [ ] **Debug-draw render regression test** — e.g. `DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, and depth vs. no-depth PSO selection. Fits naturally with Phase 14's recording `IRenderer` fake.
- [ ] **Per-pass GPU timing for the debug-draw pass** — not urgent at the current scene size.
- `ResourceRegistry<K,V>`, the cooker OBJECT library → Phase 13 Step 0. `GameContext` ownership comment → Phase 14.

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

- [x] Replace the single `memcpy` with a per-row copy loop (`d3d12_renderer.cpp:990-995`): `mappedBytes + row * alignedPitch`, where `alignedPitch = (rowPitch + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1)`; footprint `RowPitch` updated to `alignedPitch` (`:1014`)
- [x] Regression test added to `test_integrated_soak.cpp` — "UploadTexture with non-64-pixel-wide texture returns valid handle (F9 regression)": uploads a 100×100 checkerboard (raw pitch 400 B, aligned to 512 B), asserts `tex != INVALID_TEXTURE`, runs one well-formed frame. With the debug layer unconditionally on, the broken single-`memcpy` path also fires a D3D12 validation error at `CopyTextureRegion`.

#### F10. Fix EventBus thread safety *(engine.core)*
The `AssetWatcher` background thread now calls `EventBus::Publish` while the main thread calls `Subscribe`/`Unsubscribe` during game reload. There is no synchronization. This is a live data race.

- [x] **Decide the threading contract** first: either (a) add an SRWLOCK inside `EventBus` so Publish/Subscribe/Unsubscribe are individually atomic, or (b) have the background thread enqueue events into a lock-free ring buffer and drain them on the main thread at the top of the frame
- [x] Document the chosen contract as a comment on `EventBus` (and in `event_bus.hpp`)
- [x] After deciding, write the concurrent hot-reload stress test (4c below) against the new contract

#### F11. Delete the stale `event_bus.hpp` duplicate *(engine.core)*
A stale copy of `event_bus.hpp` lives in `engine/core/src/events/` while the canonical one is in `shared/include/`. Any file including via the long `../../../../` relative path silently diverges when either copy is edited.

> ⚠️ **Phantom-fixed** — `ee08cbc` removed the file from git tracking (`git rm`) but it is still physically on disk. As of the 2026-09-18 review it has actively diverged: the untracked copy is missing the entire F10 threading-contract comment block. It sits on the same include path and looks identical to tracked files in most editors — anyone editing the wrong copy reintroduces the original bug silently.

- [x] Normalize all `#include` paths to `"event_bus.hpp"` (resolved via `target_include_directories`)
- [ ] Physically delete `engine/core/src/events/event_bus.hpp` from disk (not just from git's index)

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
- [ ] ~~Migrate `sandbox/src/main.cpp` to `ScopedModule`~~ — sandbox was **dropped** from the build (`0b795ac`); `sandbox/CMakeLists.txt` and `sandbox/src/main.cpp` are still on disk untracked. Physically delete from disk to finish the cleanup.
- [x] Remove the debug `printf` block in `EditorCamera::Update` (Space key path) — it spams the console during normal editing
- [x] `#ifdef` the shader debug flags behind `_DEBUG` — done 2026-09-25 (`kShaderCompileFlags` in `d3d12_renderer.cpp`)
- [ ] Load `mesh_shader.hlsl` from a DLL-relative or compile-definition path instead of the CWD-relative `L"mesh_shader.hlsl"` (split out of the item above; still open)

  > ⚠️ **Never done** — marked `[x]` since before the 07-13 review. `git blame` confirms `d3d12_renderer.cpp:691` (`D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION`, unconditional) and `:693` (CWD-relative `L"mesh_shader.hlsl"`) both trace to 2026-07-09/10 and have never been touched. A good candidate to pair with the `NOX_ASSET_SOURCE_DIR`-style compile-definition pattern already used in `editor/CMakeLists.txt`.
- [x] Delete the empty `target_compile_definitions` stub in `tests/CMakeLists.txt` (has a "remove after capturing" comment; the capture was done)
- [x] Fix `UploadMesh` partial-failure leak — if the index-buffer upload fails after the vertex buffer succeeded, add `mesh = {}` on the failure path

*New items from 2026-07-13 review:*
- [x] Fix the shader normal transform — `mesh_shader.hlsl` now receives `gNormalMat` (inverse-transpose of world's upper 3×3) as 12 root constants (DWORDs 48-59 of slot 0); `DrawMesh` computes `Math::Transpose(Math::Inverse(worldMatrix))` per draw. Root signature slot 0 expanded from 48 → 60 DWORDs (total 62, under the 64-DWORD limit). Regression test in `test_math.cpp`: verifies diag(0.5,1,1) for a 2×-X-scale world and that a 45° normal is correctly tilted away from the stretched axis.

  > ~~⚠️ **Fix attempted but mathematically incorrect**~~ — Fixed. Column-normalization removed; `gNormalMat` is the correct inverse-transpose.
- [x] Fix `AssetWatcher::Init` return value — `editor_ui.cpp:30` ignores the return value; a watcher failure is silent
- [x] Fix `AssetWatcher::Shutdown` thread handle leak — `asset_watcher.cpp:57-58` closes the thread handle even on `WaitForSingleObject` timeout, leaving the thread running against a destroyed object
- [x] Show cooked textures in the Assets panel — `assets_panel.cpp:34` lists only `.noxmesh` files; cooked `.noxtex` assets are invisible in the panel that exists to show cooked assets
- [x] Remove unused `stb_impl.cpp` from the cooker's `CMakeLists.txt` — the cooker compiles it but never calls any `stb_image` function
- [x] Document the three run-from-`bin/` requirements (`game.dll`, `mesh_shader.hlsl`, `assets/`) in a comment or README section; derive paths from the module location once the engine matures
- [x] Update the Phase 8 milestone test count in this document — updated to 277 (`engine.tests`) + 13 (`engine.soak`) = 290 total as of 2026-09-18

*New items from 2026-09-18 review:*
- [x] Physically delete the two orphaned untracked files — `engine/core/src/events/event_bus.hpp` and `sandbox/` — from disk (confirmed gone by the 2026-09-25 review)
- [ ] *(→ Phase 13 Step 0)* Consolidate `mesh_registry.cpp` / `texture_registry.cpp` / `material_registry.cpp` into a `ResourceRegistry<Key, Value>` template — now justified by three near-identical instances (§4.5); a fourth asset type would make this unavoidable
- [x] *(→ Phase 14, closed in Phase 17 Step 2)* Resolve the `GameContext` ownership contradiction — `game_context.hpp:12` says "game.dll must never store the context beyond Init", while `game_module.hpp:33` stores `GameContext m_ctx` as a member and reads it throughout `Shutdown`/`Update`. Either update the comment or change the code; document why
- [ ] *(→ Phase 13 Step 0)* Extract cooker sources into an `engine.cooker.objects` OBJECT library — `obj_parser.cpp` and `cooker.cpp` are currently compiled directly into both `editor.exe` and `engine.cooker.exe`, the same pattern Priority-3b just fixed for `engine.core` resources

---

### Priority 5 — Long term

- **Static analysis in CI** *(→ [Phase 16](#phase-16--static-analysis-in-ci))* — add `clang-tidy` or MSVC `/analyze` as a non-blocking nightly job alongside the existing `engine.soak`/`engine.asan` job. The case is now stronger than ever: F2 (static-in-recursion) survived a phantom fix; F9's row-pitch revert appeared verbatim but went undetected for 23 commits; the shader-debug-flags checkbox has been wrong since 2026-07-09. None of these needed semantic understanding to catch — `/analyze` would very plausibly have flagged the row-pitch regression the day it landed.
- **`PhysicsModule::Shutdown` global state** — `Factory::sInstance` is not ref-counted; `Init`→`Shutdown`→`Init` in the same process is not clean. Fine now; revisit if a "restart simulation" feature is ever added.
- **Automate doc-vs-code cross-check** — three checkboxes have now been wrong across two reviews (F2, F9, shader-flags). A habit of citing a concrete `file:line` reference inside each checkbox — as the 2026-09-18 review does — makes the next verification mechanical rather than requiring a full re-read.

---

## Phase 12 — Material Registry & Per-Entity Assignment ✅

**Goals:**
- [x] Add `MaterialHandle` / `INVALID_MATERIAL` to `shared/include/types.hpp`
- [x] Add `Material` struct (`TextureHandle` + `uint32_t tint`) — replaces raw `TextureHandle` in `DrawMesh`
- [x] Implement `MaterialRegistry` in `engine/core/src/resources/material_registry.cpp` — handle/slot/occupied-flag pattern, keyed by handle rather than path; `Create`/`Destroy`/`Resolve` verbs; every public method null/invalid-checks consistently; `Shutdown()` documents why `m_nextHandle` is intentionally not reset
- [x] Add `CombineTint(uint32_t a, uint32_t b)` to `math.hpp` — standard fixed-point `×(b+1)>>8` byte-multiply per channel, correct for the RGBA8 packed-tint case
- [x] Add `MaterialRegistry` to `GameContext` and `EditorApp`; wire into the per-frame update path alongside mesh and texture registries
- [x] Inspector panel — per-entity material assignment (deferred from Phase 11); dropdowns for texture and tint colour per selected entity
- [x] Add `tests/test_material_registry.cpp` — 25 `TEST_CASE`s covering the full CRUD surface, including `Resolve` on destroyed handles and handle exhaustion
- [x] Add round-trip and override tests to `test_scene.cpp` and `test_math.cpp`

**Milestone:** ✅ Each entity in the scene can have an independently assigned material (texture + tint) editable in the inspector. The material registry follows the same handle/slot contract as mesh and texture registries. 277 unit tests in `engine.tests` + 13 in `engine.soak` = 290 total.

> **2026-09-25:** the `game.dll` draw path and inspector UI of this phase regressed during the debug-draw/logging cycle and were restored (see *2026-09-25 review fixes*). The material library now lives in its own Materials panel; the Inspector keeps per-entity assignment and tint.

---

## Phase 13 — Asset Database & UUIDs ✅

Every asset in the engine is currently identified by its file path. `game.dll` loads `"assets/cube.noxmesh"`, the registries are keyed by path, and `AssetUpdatedEvent` carries a `char path[256]`. That works until a file is renamed or moved: every reference to it breaks, and nothing can tell a moved asset apart from a deleted one plus an unrelated new one. Phase 14 is about to write asset references into scene files, so this is the last cheap moment to change what an asset reference *is*.

This phase gives every asset a permanent 128-bit UUID. The UUID lives in a `.meta` sidecar file next to the source asset and is committed to Git. Cooked files are named by UUID, the registries are keyed by UUID, and hot-reload events carry a UUID. Paths become display metadata only.

### Design decisions

**1. UUIDs are identity; handles stay the runtime index.** These do two different jobs, and the engine keeps both:

| | `AssetID` (UUID) | `MeshHandle` / `TextureHandle` |
|---|---|---|
| Lifetime | Forever — survives renames, moves, re-cooks, restarts | One process run; changes on every hot reload |
| Stored on disk | Yes — `.meta` files, cooked headers, scene files | Never |
| Used for | Referring to an asset | Indexing a GPU resource |
| Produced by | `.meta` file (generated once) | `IRenderer::UploadMesh` / `UploadTexture` |

The registry is the bridge: `Load(AssetID)` / `Get(AssetID)` → handle.

**2. `AssetID` is a 16-byte POD.** `struct AssetID { uint64_t hi, lo; }` is safe to pass across the DLL boundary (rule 1), cheap to compare (two integer compares, versus a `strcmp` over a 256-byte path), and the all-zero value is `INVALID_ASSET`. The text form is the standard lowercase `8-4-4-4-12` hex (`3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47`), used in `.meta` files, scene files and logs.

**3. Random version-4 UUIDs.** An `AssetID` is 128 random bits from a `thread_local std::mt19937_64` seeded by `std::random_device` (backed by the OS CSPRNG on MSVC). The four version bits are then set to `0100` and the two variant bits to `10`, which is what makes the value a valid RFC 9562 v4 UUID that other tools recognise. With 122 random bits, the chance of a collision among a million assets is around 10⁻²⁵. A 64-bit ID would also be safe at this scale, but the standard format costs nothing extra and plays well with external tooling.

**4. The UUID lives in a sidecar `.meta` file.** `cube.obj` gets `cube.obj.meta` in the same folder. This is essentially Unity's approach. The UUID must be attached to the *source* file, because that is the thing you rename and move, and a sidecar survives re-cooking. A single central database file was considered and rejected: every asset import touches the same file, which makes it a constant Git merge conflict, and it can silently fall out of sync with the folder. `.meta` files are small JSON documents (nlohmann-json, introduced in this phase and reused by Phase 14):

```json
{
  "uuid": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
  "type": "mesh",
  "metaVersion": 1
}
```

`type` is `"mesh"` or `"texture"`. Future importer settings (sRGB, mip generation, mesh scale) will go in this file too, which is another reason the sidecar is the right home.

**5. Cooked files are named by UUID and carry the UUID in their header.** The cooker writes `assets/<uuid>.noxmesh` and `assets/<uuid>.noxtex`. The runtime therefore never needs a path table: UUID → cooked file is a pure function (`MakeCookedPath`). Both headers gain an `AssetID` field, and the loaders check it against the requested ID, so a stray or mis-copied cooked file is rejected instead of silently loaded. The cost is that `assets/` is unreadable in Explorer; the Assets panel shows names instead.

**6. Moves and renames need no re-cook.** Because the cooked file name depends only on the UUID, moving `cube.obj` + `cube.obj.meta` into a subfolder changes nothing in `assets/`. The watcher only has to update its UUID → source-path table. This is the payoff that makes the whole phase worth it, and the milestone checks it explicitly.

**7. One writer for `.meta` files: the watcher thread.** At startup, before the watcher thread starts, `AssetDatabase::Scan` runs on the main thread. It walks the source tree, generates missing `.meta` files, and resolves duplicates. It then hands a snapshot of the UUID → path table to the watcher, which owns its private copy from then on and is the *only* code that creates or edits `.meta` files. The main-thread `AssetDatabase` mirrors changes through the existing queue-and-drain events. There is no shared mutable table and no lock, following the same model the watcher already uses for `AssetUpdatedEvent`. Editor-initiated renames in the Assets panel simply move both files on disk and let the watcher detect the move, so there is exactly one code path for moves.

*Implementation note (Step 3a):* the startup scan and the per-poll watcher logic are one class, `AssetScanner`, which compares the file system with the previous table and returns a list of changes. It never cooks or publishes; the database and the watcher each own an instance and a table, so the "one writer, no shared table" rule holds and both always classify changes identically.

**8. Explicit rules for the two classic failure cases.**
- **Duplicate UUID** (a source file copied together with its `.meta`): the file with the *newer creation time* keeps the source bytes but gets a freshly generated UUID. Creation time is used rather than write time because Windows preserves the last-write time on copy but sets a new creation time. A warning is logged either way.
- **Source moved without its `.meta`** (or `.meta` deleted): the watcher sees a source with no `.meta` and generates a new UUID. References to the old UUID break. This cannot be detected automatically, so the Assets panel is the supported way to rename and move files, and an orphaned `.meta` (a `.meta` with no source next to it) is reported as a warning so the user can put things back. Orphaned `.meta` files are never deleted automatically, because the user may be halfway through a manual move.

**9. Deleting a source keeps the cooked file until an explicit clean.** When a source disappears, the watcher emits `AssetRemovedEvent`. The registries keep the loaded resource, and the cooked file stays on disk. A "Clean Orphaned Cooked Files" action in the Assets panel deletes any `assets/<uuid>.*` whose UUID no longer has a `.meta`.

**Step 0 — Prerequisites (from Housekeeping)** ✅
- [x] Physically delete the orphaned `engine/core/src/events/event_bus.hpp` and `sandbox/` from disk (confirmed by the 2026-09-25 review)
- [x] Extract cooker sources into an `engine.cooker.objects` OBJECT library. The stb implementation moved into it as the only copy (`editor/src/stb_impl.cpp` deleted); `editor` and `engine.tests` link the library instead of compiling cooker sources themselves.
- [x] Consolidate the registries into `ResourceRegistry<Key, Traits>` (`shared/include/resource_registry.hpp`). **Deviation:** only `MeshRegistry` and `TextureRegistry` became aliases of the template. `MaterialRegistry` creates named assets in memory, is looked up by handle and has no loading or hot reload, so it stays its own class. Also:
  - The key is `ResourcePath` (normalised, case-insensitive; null / empty / too-long paths are invalid instead of silently truncated). Switching to `AssetID` means two overloads (`IsValidKey`, `DescribeKey`) plus the traits' `Load`.
  - **Failed loads are remembered and retried** (pulled forward from Step 4): the key stays registered with an invalid handle and loads on `MarkStale` + `FlushPending` or a repeated `Load`. `ForEach` skips entries that aren't loaded.
  - The old headers claimed `MarkStale` was safe from any thread; it never was (`Find` races with `Load`). The contract is now main thread only.
  - Tests: `test_resource_registry.cpp` (fake traits and context — the texture registry previously had no tests at all).

**Step 1 — `AssetID` type** ✅
- [x] `shared/include/asset_id.hpp`, included from `types.hpp`; implemented in `engine/core/src/assets/asset_id.cpp`. **Deviation:** `Generate`, `ToString` and `FromString` are members (`AssetID::Generate()`, `id.ToString(...)`, `AssetID::FromString(...)`) rather than global free functions, to avoid clashes with generic names; the struct is still a 16-byte POD (`static_assert`). `MakeCookedPath` stays a free function. The generator is seeded with eight `random_device` words through a `seed_seq`.
- [x] `tests/test_asset_id.cpp` — everything listed originally, plus a fixed sample checked against known `hi`/`lo` values (a round trip alone can't catch a bit-order mistake made the same way in both directions) and leading zeros in every group.

**Step 2 — `.meta` files and cooked formats** ✅
- [x] nlohmann-json in `vcpkg.json` and `find_package` in the root; linked `PRIVATE` to `engine.cooker.objects` only.
- [x] `shared/include/asset_meta.hpp` + `tools/cooker/src/asset_meta.cpp`. **Deviations:**
  - `ReadMeta` returns `MetaReadResult { Ok, NotFound, Malformed, UnsupportedVersion }` instead of `bool`. A meta from a newer engine must never be treated as broken and regenerated — that would give the asset a new UUID.
  - `MoveFileExA` (+ `MOVEFILE_WRITE_THROUGH`) instead of `MoveFileExW`: every path in the pipeline comes from the ANSI Win32 functions, so converting to UTF-16 could only introduce encoding mismatches.
  - Output is deterministic (`ordered_json`, fixed key order, 2-space indent), so re-writing an unchanged meta never shows up in Git. Unknown extra fields are ignored for forward compatibility.
  - `MakeMetaPath` added.
- [x] `AssetID id` at the **end** of `NoxMeshHeader` / `NoxTexHeader` (32 bytes each; `NOX_MESH_VERSION` 3, `NOX_TEX_VERSION` 2), so existing field offsets didn't move.
- [x] Loaders take the expected `AssetID` and reject a mismatch before uploading anything. *Transitional:* the parameter defaults to `INVALID_ASSET` (no check) until Step 3b.
- [x] `CookMesh` / `CookTexture` take `(src, id, dst)`. New in the cooker library: `AssetTypeFromSourcePath`, `ResolveSourceMeta` (read or create; never overwrites a malformed, newer-version or wrong-type meta), `CookSourceFile`, and `CookAll`, which resolves every meta *before* cooking so a duplicated UUID can't overwrite another asset's cooked file. Duplicates fail the batch but are never fixed by it (Decision 8 is the editor's job).
- [x] `engine.cooker.exe <source> <cookedDir>` and `--all <sourceRoot> <cookedDir>`; exceptions from `std::filesystem` are caught and reported.
- [ ] Update the CI pre-cook step to `--all` and delete the old path-named cooked files — moved to Step 3b, when the editor stops loading path-named files.
- [x] Tests: `test_asset_meta.cpp` (exact bytes written, 13 malformed variants, newer version) and `test_cooked_assets.cpp` (headers, loaders, old formats rejected, meta creation/reuse, `--all` on nested folders, duplicates).

**Step 3a — `AssetScanner` and `AssetDatabase`** (split from the original Step 3 so every delivery leaves a working editor)
- [ ] `tools/cooker/src/asset_scanner.cpp/.hpp` (in `engine.cooker.objects`) — `AssetScanner::Scan(AssetTable&)` compares the source tree with the previous table and returns `AssetChange`s (`Added`, `Moved`, `Modified`, `Removed`, each with `needsCook`) plus warnings. It writes `.meta` files where the rules say so but never cooks or publishes; `Cook(change)` is a separate call. Rules, in order within one scan:
  - A source without a meta gets one. A broken, newer-version or wrong-type meta skips the asset with a warning — and an entry the table already had for that path is **kept**, never reported as removed.
  - Duplicate UUIDs: the copy with the **oldest creation time** (Win32 `GetFileAttributesExA`, because `std::filesystem` has no creation time) keeps the UUID; ties go to the path the table knows, then to the smaller path.
  - Unknown UUID → `Added`; known at another path → `Moved` (no re-cook); known at the same path → `Modified` only if a cook is needed.
  - Table entries not seen → `Removed`. Orphaned metas → warning, never deleted.
  - **A cook is needed** when the cooked file is missing, older than the source **or its `.meta`**, or written in an older format version. This also fixes two earlier gaps: a deleted cooked file was never re-cooked, and a format bump needed the cooked folder deleted by hand.
- [ ] `editor/src/asset_database.cpp/.hpp` — `Scan(sourceRoot, cookedDir)` (never cooks), `Find`, `FindBySourcePath` (tooling only; case- and slash-insensitive), `ForEach(AssetType, fn)`, `Warnings()`, `Snapshot()` for the watcher, `DisplayName()`.
- [ ] `tests/test_asset_scanner.cpp` — everything the original Step 3 listed (metas generated and existing ones byte-identical, the older duplicate keeps the UUID, orphaned meta reported and kept, a move is exactly one `Moved` with the cooked file untouched, a deletion is one `Removed` with the cooked file kept), plus: an idle rescan reports nothing, a duplicate of an already-known asset, deleting only the source, each re-cook trigger (missing, stale source, stale meta, old format version), a broken meta on a known asset, a wrong-type meta, 40 new sources in one scan, and a missing source root.

**Step 3b — Switch the editor to UUIDs** (the rest of the original Step 3 plus Step 4, delivered together)
- [x] **Event queue data loss fixed first.** `EventQueue::Enqueue` now returns `bool` and refuses a full queue or an oversized payload instead of dropping or truncating silently. `EVENT_QUEUE_MAX_PAYLOAD` lives in its own header (`event_payload.hpp`) so event definitions can `static_assert` against it without pulling `<Windows.h>` into every module. The watcher no longer uses `EventQueue`: it has an **unbounded** `std::vector` queue behind a mutex (events per poll grow with the asset count). The two EventQueue test files use a local payload struct instead of borrowing `AssetUpdatedEvent`.
- [x] `asset_events.hpp`: `UPDATED` (16) / `ADDED` (17) / `REMOVED` (18) / `MOVED` (19), all carrying `AssetID` + `AssetType`; `ADDED` and `MOVED` also carry the relative source path (`char[232]`, `ASSET_EVENT_PATH_SIZE`). Every payload is `static_assert`ed to fit a queue slot. **Deviation:** `AssetAddedEvent` carries the path too — the database needs it to insert the record.
- [x] `AssetWatcher` rewritten on `AssetScanner` and `std::thread` (the stop signal wakes the thread immediately instead of finishing the poll interval). `Init(sourceRoot, cookedDir, snapshot, pollMs, startThread)` — the unused `eventBus` parameter is gone. `Init` runs one `ScanOnce()` synchronously so stale files are cooked before the game loads. A `Modified` change is cooked **before** its `UPDATED` event is queued. **A failed cook is not retried every poll**: it waits until the source or `.meta` changes (or Recook All), so a broken file logs one error instead of two per second. Recook All forces a cook of every known asset.
- [x] `AssetDatabase::Subscribe(EventBus*)` — `ADDED` inserts, `MOVED` updates the path, `REMOVED` erases. `EditorUI` owns the database and the watcher and runs them in the Decision 7 order: scan → subscribe → watcher from the snapshot.
- [x] `MeshRegistry` / `TextureRegistry` are `ResourceRegistry<AssetID, …>` with `Init(cookedRoot)`; the traits build the path with `MakeCookedPath` and pass the ID to the loader. `ResourceRegistry::Init` passes its root to `Traits::Load`. **Deviation:** the loaders keep `INVALID_ASSET` as a default meaning "skip the identity check" — the registries always pass the ID, and the default is kept for format tests and tools instead of rewriting every loader test.
- [x] `GameModule` marks only the registry matching the event's type stale, on `UPDATED` and on `ADDED` (the retry path for assets requested before they existed).
- [x] Temporary `AssetID` constants in `GameModule` for `cube.obj`, `floor.obj`, `checkerboard.png` and `grid.png`, matching the committed `.meta` files.
- [x] The Materials panel names textures through the `AssetDatabase` (the registry only knows IDs).
- [x] **Scanner warnings are logged once, not every poll.** `AssetScanner` returns warnings without logging them; `AssetDatabase::Scan` logs its startup warnings, and the watcher logs only warnings that weren't there on the previous poll (an orphaned `.meta` used to be logged twice a second).
- [x] **A source moved without its `.meta` keeps its UUID** (found during verification — dragging only the visible file in Explorer is an easy mistake, and it used to leave an orphaned `.meta`, a new UUID and an extra cooked file). If, in one scan, exactly one `.meta` became orphaned (the table knew its source at that path until now) for a source with the same file name and type, and exactly one meta-less source has that name, the `.meta` is moved next to the source: a normal `Moved`, reported as a warning. Ambiguous cases, an orphan from an earlier scan, and the startup scan (no previous table) never adopt.
- [x] Commit the four `.meta` files; delete the old path-named cooked files
- [ ] Switch the CI pre-cook step to `--all`
- [x] Tests: `test_mesh_registry.cpp` rewritten for `AssetID` keys (unknown ID, header mismatch rejected without upload, same-ID reload, two IDs never alias, a missing cooked file that loads after `MarkStale`); `test_resource_registry.cpp` gains root pass-through and `AssetID` key checks; `test_event_bus.cpp` gains full-queue and oversized-payload checks; new `test_asset_watcher.cpp` (`ScanOnce()` only): Init cooks synchronously, idle poll is silent, the cook happens before `UPDATED`, one `MOVED` with the new path, one `REMOVED`, **40 new assets all arrive**, Recook All, a failed cook waits for an edit, a null bus, and the database following the events.

**Step 5 — Editor Assets panel**
- [x] Lists assets from `AssetDatabase` (name, type, folder; sorted by folder, then name; text filter; tooltip with source path and UUID) instead of scanning the cooked folder
- [x] Per-asset context menu: Rename…, Move to Folder…, Copy UUID, Reveal Source in Explorer (`ShellExecuteA` + `explorer /select`, links `Shell32`). Rename keeps the extension fixed (the asset type can't change). **Deviation / refinement of Decision 7:** the panel doesn't touch the files itself — it calls `AssetWatcher::RequestMove`, which the watcher carries out at the start of its next poll (source first, then `.meta`, so a half-finished move is still recovered by the moved-without-meta rule). Every change to the source tree therefore happens on the one thread that owns the table, and the poll then reports an ordinary `MOVED`. Refused: unsafe paths (`IsSafeRelativePath`: no `..`, drive letters or reserved characters), a changed extension, an existing target. A rename that only changes letter case is refused as "already exists" on Windows.
- [x] Warnings at the top: the latest watcher poll (`AssetWatcher::CurrentWarnings()`, thread-safe) plus startup notices from `AssetDatabase::Warnings()` that are no longer current (e.g. a resolved duplicate). The watcher is given the startup warnings in `Init` so it doesn't log them a second time.
- [x] "Clean Orphaned Files…": `FindOrphanedFiles` lists cooked files that are not `<uuid>.<ext>` of a known asset (including old path-named files) and `.meta` files without a source; a confirmation lists everything. Deletion goes through `AssetWatcher::RequestCleanOrphans`, which re-checks each file against its own table and keeps anything that is in use again by then.
- [x] "Recook All" goes through the watcher's UUID path
- [x] Tests: `FindOrphanedFiles` (unknown UUID, path-named leftover, wrong extension, source-less meta; a clean project finds nothing), `IsSafeRelativePath`, `RequestMove` (new folders + new name → one `MOVED`, `.meta` moved along; unsafe / type change / existing target / missing source all refused), `RequestCleanOrphans` keeps a file that is in use, `CurrentWarnings` follows the latest poll.

**Step 6 — Soak and verification** ✅
- [x] `engine.soak`: `test_asset_soak.cpp` — 500 rename / move cycles of one asset through six nested, sibling and root folders under three names, with `ScanOnce()` after each. The cycles rotate between the three real-world paths: the Assets panel (`RequestMove`), Explorer with the `.meta`, and Explorer without it (those cycles keep the file name — a *rename* without the `.meta` can't be recognised, by design). After every step: exactly one `MOVED` for the same UUID and the new path, zero `ADDED`/`REMOVED`/`UPDATED`, the `.meta` at the new location holds the original UUID, and the `AssetDatabase` agrees. At the end the cooked file has the same last-write time and size as after the first cook, and it is still the only cooked file. Runs in well under a second (no thread, no sleeping).
- [x] Verified in the editor: renames and moves through the Assets panel and in Explorer (with and without the `.meta`) keep the cube rendering with no re-cook; editing `checkerboard.png` hot-reloads under the same UUID; a new image gets a `.meta` and a UUID-named cooked file; Clean Orphaned Files removes leftovers after confirmation.
- [x] Test count updated below

**Out of scope (future phases):** `.noxmat` material assets (the `AssetType` enum and database are designed so a new asset type is one enum value plus a cook function), entity UUIDs in scene files, importer settings in `.meta` files (the OBJ handedness override has its parser hook already, `ObjParser::Parse(path, ObjHandedness)`), asset reference counting and unloading, and dependency tracking (e.g. re-cooking a material when its texture changes).

**Milestone:** Every source asset has a committed `.meta` with a permanent UUID. Cooked files are named by UUID and verified against their header. Registries and hot-reload events use `AssetID` only; no runtime code builds a path from an asset name. Renaming or moving an asset (with its `.meta`) is detected as a move and causes no re-cook and no broken reference. ✅ Reached 2026-09-28 — 391 unit tests in `engine.tests` + 15 in `engine.soak` = 406 total.

**Where Phase 13 ended up differing from the plan** (details in each step): the registry template covers meshes and textures only; `ReadMeta` distinguishes a newer-version meta from a broken one; Step 3 was split into a testable scanner (3a) and one switch-over delivery (3b, which absorbed Step 4); one `AssetScanner` serves both the startup scan and the watcher; the event queue no longer loses events silently; the watcher is the only thread that changes the source tree — including the panel's renames, moves and clean-ups; and a source moved without its `.meta` keeps its UUID. Found along the way: the OBJ importer now detects left-handed files, and asset hot reload had silently not worked since the queue-and-drain change.

### Project Layout additions

```
/
├── shared/
│   └── include/
│       ├── asset_id.hpp            # AssetID, AssetType, Generate/ToString/FromString, MakeCookedPath
│       ├── asset_meta.hpp          # AssetMeta, ReadMeta/WriteMeta, MetaReadResult
│       └── resource_registry.hpp   # ResourceRegistry<Key, Traits>, ResourcePath
│
├── engine/
│   └── core/
│       └── src/
│           └── assets/
│               └── asset_id.cpp
│
├── tools/
│   └── cooker/
│       └── src/
│           ├── asset_meta.cpp      # in engine.cooker.objects (nlohmann-json lives here)
│           └── asset_scanner.cpp/.hpp # change detection shared by the database and the watcher
│
├── editor/
│   ├── assets/
│   │   ├── cube.obj
│   │   ├── cube.obj.meta           # committed — holds the permanent UUID
│   │   └── …
│   └── src/
│       └── asset_database.cpp/.hpp # main-thread UUID ↔ source path table
│
├── assets/                         # cooked output — <uuid>.noxmesh / <uuid>.noxtex
│
└── tests/
    ├── test_resource_registry.cpp
    ├── test_obj_handedness.cpp
    ├── test_asset_id.cpp
    ├── test_asset_meta.cpp
    ├── test_cooked_assets.cpp
    ├── test_asset_scanner.cpp      # scanner + database
    ├── test_asset_watcher.cpp
    └── test_asset_soak.cpp         # engine.soak — 500 rename / move cycles
```

---

## Phase 14 — Scene Serialization & Play Mode ✅

Right now the scene is code, not data. `GameModule::Init` creates the floor and box, hardcodes which mesh and texture each one draws with, and destroys them again in `Shutdown`. Inspector edits are lost when the editor closes, and every `game.dll` hot reload tears the scene down and rebuilds it. The inspector can tweak things but the editor cannot *author* anything.

This phase makes the scene a file. Entities, hierarchy, transforms, mesh and texture references (as Phase 13 `AssetID`s), materials and rigidbodies are saved to a `.noxscene` file and loaded back. Rendering and physics become data-driven systems that iterate components instead of `game.dll` code that knows about two specific entities. On top of that, the editor gets an Edit / Play / Stop mode. Pressing Play snapshots the scene and Stop restores it. That is also the proper fix for the physics-vs-inspector fight that `lastPhysX/Y/Z` currently works around.

### Revisions after Phase 13 (2026-09-28)

The design below was written before Phase 13. Reviewing it against the engine as it is now kept Decisions 1–9, but changed the following. The steps further down already include these changes.

1. **Scenes are source data, in `game/assets/scenes/`.** The original plan put `default.noxscene` in `assets/scenes/`, but since Phase 13 `assets/` is the cooked output folder in the build directory (not committed, deletable). The asset scanner ignores unknown extensions, so a `.noxscene` gets no `.meta` and no cooking. (A scene can get its own UUID once scenes reference each other.)
2. **Asset hot reload moves from `GameModule` to the editor.** Today `GameModule` listens to `EVENT_ASSET_UPDATED` / `ADDED` and marks the registries stale. Once the editor owns the scene (Decision 7), textures and meshes must also reload when no game is loaded, so an editor-side `AssetReloader` takes over that subscription.
3. **Scene systems get their own OBJECT library, `engine.systems.objects`** (`engine/core/src/systems/`), linked only by the editor and the tests. `game.dll` links `engine.core.objects`, and an OBJECT library brings all of its object files into every target — putting the serializer, `RenderSystem` and `PhysicsSync` (and nlohmann-json) into `engine.core.objects` would have put them all into `game.dll`.
4. **One atomic file write.** `WriteFileAtomic(path, data, size)` in `engine.core` (temp file → `MoveFileExA` with `REPLACE_EXISTING | WRITE_THROUGH`), used by both `WriteMeta` and `SaveToFile`, instead of the `MoveFileExW` the original plan named: Phase 13 chose the ANSI API because every path in the pipeline is ANSI. The file dialogs use `GetOpenFileNameA` / `GetSaveFileNameA` for the same reason.
5. **Materials:** the Materials panel lists *every* texture asset from the `AssetDatabase`, not only loaded ones. Material edits set the scene's dirty flag, because materials are saved with the scene.
6. **Registries gain `Request(id)`**: register an ID and load it at the next `FlushPending`, without loading now. It lets code that runs mid-frame (an editor panel) ask for an asset without breaking the `UploadMesh` / `UploadTexture` frame-safety contract, and it is what `SceneAssets::EnsureLoaded` builds on.
7. **One shared test fake**, `tests/support/stub_renderer.hpp` (`RecordingRenderer`: counts uploads and destroys, records every `DrawMesh`), plus `tests/support/cooked_files.hpp`. The existing hand-written stubs move over as their files are touched.
8. **Test folders:** the serializer, render-system and physics-sync tests go into `tests/systems/`; the new `IScene` cases into `tests/modules/test_scene.cpp`.
9. **A scene referring to a deleted asset** keeps drawing what is loaded (Decision 9 of Phase 13); after a restart that entity draws nothing, without an error. The inspector shows a warning for a missing reference (Step 4).

**Delivery order.** Like Phase 13, every delivery leaves a working editor:

| Delivery | Contents | Editor after this |
|---|---|---|
| 1 | Step 1: components, `IScene` API, `MaterialAsset` → `AssetID`, `Request`, shared test fake | as before (the game still builds the scene) |
| 2 | Step 2: serializer, `WriteFileAtomic`, `engine.systems.objects` | as before; serializer fully tested |
| 3 | Step 3 + switch-over: `SceneAssets`, `RenderSystem`, `PhysicsSync`, `AssetReloader`; the editor loads `default.noxscene`, `GameModule` stops creating entities | scene from a file, rendered by the editor |
| 4 | Step 5: Play mode — **before** Step 4, because once the scene comes from a file physics must run somewhere | Play / Stop works |
| 5 | Step 4: File menu, dirty flag, scene tree editing, Mesh / Rigidbody inspector | full authoring |
| 6 | Step 6: soak and verification | |

### Design decisions

**1. Runtime handles are never written to disk.** `MeshHandle`, `TextureHandle`, `MaterialHandle`, `BodyID` and `EntityID` are slot indices that only mean something inside one process run. Texture and mesh handles even change on every hot reload, because `FlushPending` uploads a new resource and destroys the old one. The file stores *stable* references instead, and for assets that means the Phase 13 `AssetID`:

| Runtime value | Stored in the file as | Resolved on load by |
|---|---|---|
| `EntityID` | index into the file's `entities` array | serializer builds a `fileIndex → EntityID` table |
| `MeshHandle` | asset UUID string | `MeshRegistry::Load` / `Get(AssetID)` |
| `TextureHandle` | asset UUID string | `TextureRegistry::Load` / `Get(AssetID)` |
| `MaterialHandle` | index into the file's `materials` array | `MaterialRegistry::Create` per entry, index → handle table |
| `BodyID` | not stored — rigidbody *settings* are stored, bodies are created on Play | `PhysicsSync::Begin` |

Because references are UUIDs, renaming or moving an asset after a scene is saved does not break the scene. The trade-off is that a raw `.noxscene` is less readable than one full of paths; the inspector and the Assets panel show names instead.

**2. Components store `AssetID`s, and handles are looked up at draw time.** The new `MeshComponent` stores the mesh's `AssetID`, not a `MeshHandle`. The same change applies to `MaterialAsset`, which stores its texture's `AssetID`, not a `TextureHandle` (see Step 1). This is the only way to survive hot reload. With the current code, a texture hot-reload gives the texture a new handle while any `MaterialAsset` still holds the old, destroyed one. The cost is a registry lookup (a 16-byte compare over ≤ 64 entries) per draw, which is irrelevant at this scale. A cached handle plus a registry generation counter is the fix if profiling ever says otherwise.

**3. Text format (JSON), parsed with nlohmann-json.** A scene file is diffed and merged in Git, and read by a human when something breaks. A binary format like `.noxmesh` optimises for load speed, which does not matter yet. nlohmann-json is already in the build from Phase 13 (`.meta` files). Here it is used *only inside* `scene_serializer.cpp`, and its header is never included from `shared/include/`. It is parsed with `allow_exceptions = false` plus `contains()` / `is_*()` checks, so no exception can escape. That is DLL rule 2 applied even though the serializer is statically linked. A cooked binary `.noxscene` for shipping builds can come later, the same way `.obj` → `.noxmesh` works.

**4. Parse fully, validate, then apply (transactional load).** Loading happens in two stages. First, the JSON is parsed into an intermediate `SceneData` struct (plain vectors of records) and validated completely: version, index ranges, and enum strings. Only if that succeeds is the live scene cleared and rebuilt. A corrupt or half-written file therefore can never leave the editor with half a scene. The same pattern appears later in any serious loader (level streaming, save games).

**5. Parents come before children in the file.** The serializer writes entities depth-first, so every entity's `parent` index is smaller than its own index (or `-1` for roots). On load, "parent index < own index" is checked per entity. That single rule also makes cycles impossible to express, so no graph walk is needed to validate the hierarchy.

**6. The serializer does not touch the GPU.** `SceneSerializer` only talks to `IScene` and `MaterialRegistry`. Loading assets referenced by the scene is a separate step, `SceneAssets::EnsureLoaded`, called outside `BeginOffscreen`/`EndOffscreen` alongside `FlushPending`. This respects the `UploadMesh` frame-safety contract, and it means the serializer can be unit-tested with no renderer at all.

**7. The scene belongs to the editor, and `game.dll` only adds behaviour.** Entities are no longer created or destroyed by `game.dll`. The editor loads the scene; `RenderSystem` draws it; `PhysicsSync` simulates it during Play. `GameModule::Update` runs *only* in Play mode and finds entities it cares about by name. A `game.dll` hot reload therefore no longer destroys and recreates the scene. It only swaps behaviour code, which is what hot reload is for.

**8. Play mode is a serialized snapshot.** Pressing Play serializes the scene to an in-memory string. Pressing Stop destroys all bodies and deserializes the snapshot, so nothing that happened during Play survives. This is the same idea as play mode in Unity, where changes made while playing are thrown away on exit. It reuses the serializer rather than writing a second "copy the world" path. One consequence is that `EntityID`s change after Stop, so the editor clears the selection.

**9. Only root entities get simulated.** Jolt bodies live in world space, while the scene stores *local* transforms. For this phase, `PhysicsSync` only creates bodies for root entities with a `RigidBodyComponent`. A rigidbody on a parented entity is skipped with a one-time log warning. Collider sizes are explicit component values and are not derived from the entity's scale.

### `.noxscene` format (version 1)

```json
{
  "format": "noxscene",
  "version": 1,
  "materials": [
    { "name": "checker", "texture": "8b1d4f60-2c3a-4e7b-9d15-0a6e3f2c7b91", "tint": "FFFFFFFF" },
    { "name": "grid",    "texture": "c47e0a92-5f18-4b3d-a6c2-91d8e4f0b536", "tint": "FFFFFFFF" }
  ],
  "entities": [
    {
      "name": "Floor",
      "parent": -1,
      "order": 0,
      "transform": { "position": [0, -1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
      "mesh": "e2c95b07-1a4f-4d68-8b3e-7f0c2d9a6154",
      "material": { "index": 1, "tintOverride": "FFFFFFFF" },
      "rigidbody": { "shape": "box", "motion": "static", "halfExtents": [10, 0.5, 10] }
    },
    {
      "name": "Box",
      "parent": -1,
      "order": 1,
      "transform": { "position": [0, 5, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
      "mesh": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
      "material": { "index": 0, "tintOverride": "FFFFFFFF" },
      "rigidbody": { "shape": "box", "motion": "dynamic", "halfExtents": [0.5, 0.5, 0.5], "mass": 1.0 }
    }
  ]
}
```

These rules apply to every field:
- `format` must equal `"noxscene"`, and `version` must equal `NOX_SCENE_VERSION`. Either mismatch rejects the file, the same as the magic/version check in `.noxmesh`.
- `transform` is required. `mesh`, `material` and `rigidbody` are optional; a missing key means that component is absent.
- Asset references (`mesh`, material `texture`) are `AssetID` strings in the Phase 13 text form. A malformed UUID string rejects the file. A well-formed UUID that no asset has is accepted: the reference is kept and simply fails to resolve at draw time, so deleting an asset never makes a scene unloadable.
- Tints are the packed `uint32_t` written as 8 hex digits, exactly as stored in memory. They are *not* a CSS `#RRGGBB` colour, which avoids any byte-order reinterpretation.
- The `rigidbody` shape is one of `"box"` / `"sphere"` / `"capsule"`, with fields as in `BodyDesc` (`halfExtents`, `radius`, `halfHeight`). `motion` is one of `"static"` / `"dynamic"` / `"kinematic"`. Enums are stored as strings, not integers, so reordering an enum in C++ can never silently change a saved scene.
- An unknown top-level key or unknown entity key is ignored, so newer files still load in older builds. An out-of-range index, a bad enum string or a wrong array length rejects the whole file.
- A float round-trips exactly. The serializer uses nlohmann-json with **`float`** as its number type, so each value is written as the *shortest* text that reads back as the same float (`0.1`, not the `0.10000000149011612` a `double`-typed document would print) and is parsed straight to `float`, avoiding double-then-float double rounding. The round-trip tests use exact `==`, not an epsilon, and check that save → load → save is byte-identical.
- Number arrays (`position`, `rotation`, `scale`, `halfExtents`) are written on one line — `"position": [0.1, 5.0, 0.0]` — instead of one element per line.
- Rigidbody fields are written only when they apply: `halfExtents` for boxes, `radius` for spheres, `radius` + `halfHeight` for capsules, and `mass` for everything that isn't static. Missing optional fields load as the `RigidBodyDesc` defaults.

**Step 0 — Prerequisites** ✅
- [x] Phase 13 complete: `AssetID`, `.meta` files, UUID-keyed registries, and nlohmann-json in the build
- [x] Shader debug flags behind `_DEBUG` (done 2026-09-25). *(Still optional:* the CWD-relative shader path.)

**Step 1 — Components and `IScene` API** ✅ *(Delivery 1)*
- [x] `ShapeType` and `MotionType` moved from `i_physics.hpp` into `types.hpp`, so `i_scene.hpp` uses them without including the physics interface
- [x] `RigidBodyDesc` POD in `types.hpp`: `shape`, `motion`, `halfExtents`, `radius`, `halfHeight`, `mass` (defaults: a dynamic 1 kg box of half-extent 0.5). No position or rotation — those come from the transform.
- [x] `MeshComponent { AssetID mesh; }` and `RigidBodyComponent { RigidBodyDesc desc; }` in `scene_manager.hpp`
- [x] `IScene` gained `SetMesh` / `GetMesh` (`INVALID_ASSET` removes), `SetRigidBody` / `GetRigidBody` (`nullptr` removes; getters return `false` and leave the output untouched when the component is missing), `SetEntityName`, `GetAllEntities` (null buffer returns the total), `FindEntityByName` (exact, case-sensitive) and `Clear()`
- [x] `MaterialAsset` is now `{ char name[64]; AssetID texture; uint32_t tint; }`. **API as built:** `Create(name, AssetID texture = INVALID_ASSET, uint32_t tint = white)`, `SetTexture`, `SetTint` (replacing `SetMaterial(handle, Material)`), and `Resolve(MaterialHandle, const TextureRegistry*)`, which looks the texture's current handle up on every call; a null registry or an unloaded texture resolves to `INVALID_TEXTURE` with the material's tint. The temporary `GameModule::SyncMaterialTextures` workaround is deleted. The Materials panel picks from every texture asset in the database and calls `TextureRegistry::Request`.
- [x] `ResourceRegistry::Request(key)` (Revision 6)
- [x] Tests: 8 new `test_scene.cpp` cases (names, `GetAllEntities` counting and capacity, `FindEntityByName`, mesh and rigidbody round trips and removal, components independent of each other, `Clear()` then `CreateEntity`); `test_material_registry.cpp` rewritten for the new API plus a texture-resolution suite against a real `TextureRegistry` — including **`Resolve` following a texture hot reload to the new handle**; 4 `Request` cases in `test_resource_registry.cpp`. First users of `tests/support/`.

**Step 2 — Scene serializer** ✅ *(Delivery 2)*
- [x] OBJECT library `engine.systems.objects` in `engine/core/CMakeLists.txt` (`engine/core/src/systems/`), linked by the tests (and the editor from Delivery 3) only, with nlohmann-json `PRIVATE` (Revision 3)
- [x] `shared/include/file_utils.hpp` + `engine/core/src/io/file_utils.cpp`: `WriteFileAtomic` and `ReadWholeFile(path, out, maxSize)`. `WriteMeta` / `ReadMeta` now use them too, so there is one atomic-write implementation (Revision 4).
- [x] `shared/include/nox_scene.hpp` — `NOX_SCENE_VERSION = 1` and `SceneResult { bool ok; char message[256]; }`
- [x] `shared/include/scene_serializer.hpp` + `engine/core/src/systems/scene_serializer.cpp`, namespace `SceneSerializer`: `SaveToString`, `LoadFromString`, `SaveToFile`, `LoadFromFile` (errors are prefixed with the file path), `SaveSubtreeToString`, `LoadAdditiveFromString`. The header doesn't include nlohmann.
  - **Additive load, as built:** file roots become children of a given parent (or roots) and are placed *after* the existing siblings; `outFirstRoot` returns the first created root. A file material identical to an existing one (same name, texture and tint) **reuses** that material instead of creating a copy, so Duplicate doesn't multiply materials.
  - A material whose handle was deleted is not saved; the entity is saved without a material (it drew white anyway).
  - Names with invalid UTF-8 are written with U+FFFD instead of throwing; the serializer never throws.
- [x] Save writes entities depth-first by sibling order (Decision 5); sibling `order` values are written as positions 0…n−1. A material is written only if an entity references it, indices in first-use order.
- [x] Load is transactional (Decision 4): parse → `SceneData` → validate → only then `Clear()` + `MaterialRegistry::Shutdown()` + rebuild. Messages say where the problem is (`entities[1].parent: 1 is not < 1`, `entities[0].material.index: 5 is out of range (1 materials)`).
- [x] `tests/systems/test_scene_serializer.cpp` (31 cases): a rich scene (every shape and motion type, reordered siblings, a nested hierarchy, a shared and an unused material, awkward floats) compared field by field after a round trip; **save → load → save byte-identical**; the shared material still shares one handle; loading replaces the previous scene; an empty scene; a deleted material; an unknown mesh UUID; unknown keys; the example from this document; 14 rejection cases that each leave the scene untouched; Duplicate of a subtree (placement, hierarchy, material reuse); additive roots; a failed additive load; file round trip, missing file and broken-file messages. `tests/core/test_file_utils.cpp` (3 cases) covers the file helpers.

**Step 3 — Data-driven systems (render, assets, physics)** ✅ *(Delivery 3 — the switch-over)*
- [x] `SceneAssets::EnsureLoaded(IScene*, const MaterialRegistry*, MeshRegistry*, TextureRegistry*)`. **Deviation:** no `IRenderer` parameter — it doesn't load, it **`Request`s** every mesh and material texture, and the registries load them at their next `FlushPending`. All GPU uploads therefore stay at the one safe point in the frame, and `EnsureLoaded` can be called from anywhere on the main thread. Already-loaded IDs are left alone. Nothing is unloaded in this phase.
- [x] `RenderSystem::Draw(IScene*, const MeshRegistry*, const MaterialRegistry*, const TextureRegistry*, IRenderer*)` — mesh by `AssetID`, `Resolve` + `CombineTint`, world transform; an unloaded mesh is skipped silently, no material draws the white fallback. The editor calls it every frame between `BeginOffscreen` and `EndOffscreen`, before `game->Update`.
- [x] `class PhysicsSync` — `Begin` / `Step` / `OnTransformEdited` / `End`, plus `IsActive`, `BodyCount`, `BodyOf`. Bodies for root rigidbody entities only (parented ones are skipped with a warning per `Begin`); only **dynamic** bodies write back into their entities. Collider sizes come from the component, not the entity scale. *Wired into the editor in Delivery 4 (Play mode) — until then the scene is static.*
- [x] Editor-side `AssetReloader` (`editor/src/asset_reloader.cpp/.hpp`) subscribes to `EVENT_ASSET_UPDATED` / `ADDED` and marks the matching registry stale; `GameModule` no longer subscribes (Revision 2)
- [x] **The switch-over:** the editor loads `game/assets/scenes/default.noxscene` (`NOX_DEFAULT_SCENE`) after the registries are initialised, calls `EnsureLoaded`, draws with `RenderSystem` every frame, and releases the registries itself at shutdown. A missing or broken scene file logs a warning and starts empty. `default.noxscene` was written by the serializer and reproduces the old `GameModule::Init` setup (floor + box, same meshes, textures, positions and body settings, materials "Grid" and "Checker").
- [x] **`GameModule` cleanup (moved here from Step 5):** no asset constants, entities, bodies, materials, draws, physics step, edit-detection block or asset subscriptions any more; `GameState` is `{ score, levelIndex }`. The debug-draw demo finds the box with `FindEntityByName("Box")`. A hot reload therefore no longer touches the scene. (The first reload after this change logs a `LoadState size mismatch` once — the old blob no longer matches the smaller `GameState`.)
- [x] `tests/systems/test_physics_sync.cpp` (5 cases, real `engine.physics.dll`): body count after `Begin` with a parented rigidbody and a plain entity skipped; the default-scene box falls and rests at y ≈ 0 while the static floor doesn't move; `OnTransformEdited` teleports; `Begin` → `End` twice; calls without `Begin` or with null arguments are harmless.
- [x] `tests/systems/test_render_system.cpp` (9 cases) with the shared `RecordingRenderer`: only mesh entities draw; an unloaded mesh is skipped; the world matrix equals `GetWorldTransform` (through a rotated, scaled parent); the texture's current handle and `CombineTint(asset, override)`; no / deleted material → white; null arguments. `SceneAssets`: requests load only at `FlushPending`, already-loaded assets aren't reloaded, a missing asset loads once it exists.
- [x] `tests/systems/test_asset_reloader.cpp` (3 cases): `UPDATED` reloads a mesh (a texture-typed event with the same ID doesn't), `ADDED` loads a texture requested before it existed, nothing after `Shutdown`.
- [x] **Found while verifying (game.dll hot reload lost the game and its state):** `ScriptingModule::ReloadGame` saved state and shut the old game down *before* copying the new DLL. While the linker is still writing `game.dll` the copy fails (error 2 / 32), so the old game was already gone and its saved state thrown away — "0 bytes of state preserved" on the attempt that finally worked. Now the new DLL is copied and loaded first (`StageDLL`); only when that succeeds is the old game saved, shut down and unloaded, and the new one created (`ActivateDLL`) and given the state. A copy that fails keeps the current game running and is retried every 250 ms, up to 20 times. Temp copies get a counter in their name, because the old copy is now still loaded while the new one is made. Tests: a reload against an exclusively locked `game.dll` keeps the running game and its score, and the retry after unlocking carries the score over; two back-to-back reloads; "ReloadGame preserves state" now actually checks the score.
- [ ] Move the remaining hand-written `IRenderer` stubs (`test_mesh_registry`, `test_mesh_loader`, `test_cooker`, `test_cooked_assets`) to `RecordingRenderer` — deferred: they work, and each file will move over the next time it is touched

**Step 4 — Editor: files, entity editing, inspector** ✅ *(Deliveries 5a — files — and 5b — editing)*
- [x] **File** menu: New Scene (`Ctrl+N`), Open Scene… (`Ctrl+O`), Save Scene (`Ctrl+S`; Save As when the scene has no file yet), Save Scene As… (`Ctrl+Shift+S`), Exit — all but Exit disabled while playing. Win32 `GetOpenFileNameA` / `GetSaveFileNameA` filtered to `*.noxscene`, starting in `game/assets/scenes` (`NOX_SCENE_DIR`), with `OFN_NOCHANGEDIR` so a dialog never changes the working directory the cooked assets and the shader are loaded from (links `Comdlg32`).
- [x] `editor/src/scene_document.cpp/.hpp` — `SceneDocument`: current path, `New` / `Open` / `Save` / `SaveAs`, `DisplayName`, and unsaved-change tracking in two layers:
  - `MarkDirty()`, called by every inspector and Materials panel edit, drives the `*` in the window title (`Nox Editor - default*`, plus `[Playing]` while playing). Ignored while playing — Stop discards those edits.
  - `HasUnsavedChanges()` is **exact**: the scene serialized now vs. as last saved or opened. It is what New, Open and closing the editor ask, so an edit that forgot `MarkDirty` can never be lost silently, and one undone by hand doesn't prompt.
  - A failed `Open` leaves the scene, the path and the dirty state untouched.
- [x] "Unsaved Changes — Save / Discard / Cancel" before New, Open (menu, shortcut or Assets panel) and closing the editor. Save only continues if the save really happened (not cancelled in the dialog, not failed). **Closing:** the editor intercepts `WM_CLOSE` in its window procedure and asks first; File > Exit does the same, stopping Play first. **Escape no longer quits the editor** — it cancels dialogs and popups.
- [x] On startup the editor opens `game/assets/scenes/default.noxscene` through the document (so it is the current file); if that fails it starts an empty, untitled scene
- [x] Assets panel: a **Scenes** section listing `game/assets/scenes/*.noxscene` (re-scanned at most once a second); double-click opens one, through the unsaved-changes prompt
- [x] Every open / save result is logged; a failed load shows `SceneResult::message`
- [x] `tests/systems/test_scene_document.cpp` (11 cases): fresh document, Save As, Save without a file, Open (replaces, sets the path, notifies), a failed Open changes nothing, New, the dirty flag, **an unmarked edit found by the exact check**, an edit undone by hand, edits while playing, Save As into a missing folder
- [x] **Found while verifying 5a — nothing may depend on the working directory.** `OFN_NOCHANGEDIR` is documented as *ineffective for `GetOpenFileName`*: File > Open changed the working directory to the folder the user browsed to, and because the cooked folder was the relative path `"assets"`, the watcher cooked into `game/assets/scenes/assets/…`, one level deeper per Open. Fixed twice over: the cooked folder is now absolute (`<editor.exe folder>/assets`, resolved at startup) for the watcher, database and registries, and both dialogs restore the working directory afterwards (`WorkingDirectoryGuard`), which also covers the still CWD-relative shader path.
- [x] Scene tree (`editor/src/panels/scene_tree_panel.*`): right-click an entity for Create Child, Rename (`F2`, inline text field — Enter keeps, Escape cancels), Duplicate (`Ctrl+D`), Delete (`Del`); right-click empty space for Create Empty. New entities are selected and open straight into rename. Shortcuts work while the Scene Tree has focus. Everything is disabled while playing and marks the scene dirty. Edits are collected while the tree is drawn and applied afterwards. The fixed 256-root limit is gone.
- [x] **Delete removes the whole subtree** (decided 2026-09-28, like Unity, Unreal and Godot); `IScene::DestroyEntity` itself keeps moving children up, for any other caller. The operations live in `editor/src/scene_edit.*` (`SceneEdit::CreateEntity` — appended after the existing siblings, `DeleteSubtree` — children first, `IsInSubtree`, `Duplicate` — `SaveSubtreeToString` + `LoadAdditiveFromString`, the copy appended under the same parent, materials shared), so they are unit-tested without ImGui.
- [x] `IScene::GetParent(EntityID)` added (roots and unknown entities → `INVALID_ENTITY`); `SceneEdit` needed it and walking every entity to find a parent was quadratic.
- [x] Inspector **Mesh** section: every mesh asset from the `AssetDatabase` by name (tooltip: source path), plus "(none)". Picking one calls `SetMesh` and `MeshRegistry::Request` — the same safe-point loading `SceneAssets::EnsureLoaded` uses.
- [x] Inspector **Rigidbody** section: Add Rigidbody (a dynamic 1 kg box), shape, only the sizes the shape uses (box half extents / sphere radius / capsule radius + half height, all ≥ 0.001), motion, mass (not for static), Remove Rigidbody. Disabled while playing — bodies are built from these settings when Play starts. A rigidbody on a parented entity shows "Not simulated: only root entities get a physics body" (Decision 9).
- [x] Inspector warnings for a mesh or material texture whose asset no longer exists (Revision 9): the entity is simply not drawn / drawn untextured
- [x] Tests: `tests/systems/test_scene_edit.cpp` (7 cases — creation order at the root and under a parent, `DeleteSubtree` of a root and of a middle entity leaving parent and siblings, unknown entities, `IsInSubtree`, `Duplicate` of a subtree with every component and a shared material, `Duplicate` of a root and of an unknown entity); `GetParent` in `test_scene.cpp`

**Step 5 — Play mode and `game.dll` cleanup** ✅ *(Delivery 4 — built before Step 4)*
- [x] `editor/src/play_controller.cpp/.hpp` — `PlayController` with `Mode { Edit, Play, Paused }`, owning the snapshot string and the `PhysicsSync`:
  - **Play**: `SaveToString(snapshot)` (if that fails: stay in Edit, logged) → `PhysicsSync::Begin` → Play
  - **Per frame** (`Update(dt, game)`): Play → `PhysicsSync::Step(dt)` then `game->Update(dt)`; Paused → only a requested single step, with a fixed `1/60` s; Edit → nothing. `game` may be null. The editor calls it *before* `RenderSystem::Draw`, inside the offscreen pass, so the scene is drawn where physics left it; the scene is drawn in every mode.
  - **Pause / Resume / StepOnce**
  - **Stop**: `PhysicsSync::End` → `LoadFromString(snapshot)` → `SceneAssets::EnsureLoaded` → Edit → `onSceneRestored` (the editor clears the selection, because entity IDs change). Closing the editor while playing stops first, while physics and the registries are still alive.
- [x] Viewport toolbar: Play / Pause / Resume / Step / Stop, a "PLAYING — changes are discarded on Stop" (or PAUSED) label, and an orange (playing) or blue (paused) 3 px border around the image
- [x] While playing, File > New / Open / Save are disabled (the scene-tree actions don't exist until Step 4, which must disable them the same way). Inspector transform edits are forwarded to `PlayController::OnTransformEdited` → `PhysicsSync::OnTransformEdited`.
- [x] `GameModule` cleanup — done in Delivery 3 (see Step 3)
- [x] `game_context.hpp`: `game.dll` *may* store the context; every pointer stays valid from `Init` until `Shutdown` returns, and a fresh context is passed after every hot reload
- [x] Scripting test: hot-reloading `game.dll` (and even unloading it) leaves the scene's entities and transforms unchanged
- [x] `tests/systems/test_play_controller.cpp` (8 cases, real Jolt, counting fake game): Edit runs nothing; Play creates the bodies and steps physics and the game; **Stop restores the authored scene exactly** (transform `==`, a renamed entity, an entity spawned while playing, a material tint changed while playing) and destroys every body; Pause freezes both, Step advances exactly one frame; a transform edit while playing teleports the body; invalid transitions are ignored; five Play → Stop rounds in a row; Play without a game loaded still simulates.

**Step 6 — Soak and verification** ✅ *(Delivery 6)*
- [x] `tests/soak/test_scene_soak.cpp` in `engine.soak` (fixed random seeds, so every failure reproduces):
  - **1,000 Play → Stop cycles** (real Jolt) on the default scene plus three stacked boxes, stopping after 1–45 frames so bodies are stopped while falling, colliding and resting. The scene serializes to exactly the authored text (every 100 cycles and at the end — every transform identical), the entity and material counts never change, no body is left, and the process handle count stays within 10 of its warmed-up value.
  - **5,000 random entities** — random hierarchy (deep chains and wide fans), transforms, meshes, 40 materials with random tints, rigidbodies of every shape and motion type — survive save → load → save **byte-identically** (about 2 MB; well under a second).
  - **2,000 random scene-tree edits** (create root, create child, duplicate, delete subtree, rename) — afterwards duplicates still share their materials, and save → load → save is still exact.
- [ ] Run the soak and ASAN nightly job and check it covers the new tests *(CI configuration is outside this repository snapshot)*
- [x] Verified in the editor: entities authored with mesh, material and rigidbody, saved, and identical after a restart; Play → they fall → Stop → back at their authored positions; File menu, unsaved-changes prompt, scene tree editing and hot reload all checked during Deliveries 3–5b
- [x] Test count updated below

**Housekeeping after Phase 14** (2026-09-28)
- [x] The last four hand-written `IRenderer` stubs (`test_mesh_loader`, `test_cooker`, `test_cooked_assets`, `test_mesh_registry`) replaced by `RecordingRenderer`, which gained last-upload capture (`lastVertexCount`, `lastIndexCount`, `firstVertex`, `firstIndex`). An `IRenderer` change now touches one test file.
- [x] The renderer finds `mesh_shader.hlsl` next to `engine.renderer.dll` by absolute path (`GetModuleHandleExW` + `GetModuleFileNameW`) instead of the working directory — the last path in the engine that depended on it. A missing shader logs the full path it looked for.
- [x] The project-layout tree and the abbreviated `tests/CMakeLists.txt` above updated for the grouped `tests/` folders
- [x] CI (`.github/workflows/ci.yml`): a **Cook game assets** step runs `engine.cooker.exe --all game\assets build\Debug\bin\assets` after the build, so a broken `.meta` or a duplicate UUID in the real assets fails the run; the build now also compiles `editor`, `engine.cooker`, `engine.platform` and `engine.debugdraw` (editor-only code was never compiled by CI); the nightly job already builds `engine.physics` for the scene soak. The Discord message names the failing stage.
- [x] **Test names must be ASCII and must not contain `;`** — a **Check test names** step enforces it before anything is built. Found while wiring CI: nine Phase 13–14 test names used `→` (the known Windows-runner code-page problem) or `;`, which CMake treats as a list separator, splitting a CTest name in two halves that each match no test and so pass *vacuously*. All renamed (`->`, `,`).

**Out of scope (future phases):** undo/redo (serialized snapshots make a cheap first version possible later), prefabs, standalone `.noxmat` material asset files, entity UUIDs, asset reference counting and unloading, cooked binary scenes, simulated rigidbodies on parented entities, auto-fitting colliders to mesh bounds, and multiple or streamed scenes.

**Milestone:** The editor opens `default.noxscene` and shows the floor and box without `game.dll` creating anything. A new entity with a mesh, material and rigidbody can be authored, saved, and restored exactly after restarting the editor. Pressing Play simulates the scene and Stop returns it to its authored state. Hot-reloading `game.dll` no longer rebuilds the scene. `GameModule` contains only gameplay code. ✅ Reached 2026-09-28 — 489 unit tests in `engine.tests` + 18 in `engine.soak` = 507 total.

**Where Phase 14 ended up differing from the plan** (details in each step): the nine revisions after Phase 13 (scenes in `game/assets/scenes`, an editor-side `AssetReloader`, a separate `engine.systems.objects` library, one `WriteFileAtomic`, `Request`-based loading, a shared test renderer); Play mode was built before the editing tools; `SceneAssets::EnsureLoaded` requests instead of loading, so it needs no renderer; the `GameModule` cleanup moved into the switch-over; the serializer writes floats in their shortest exact form; unsaved changes are tracked by a dirty flag *and* an exact comparison; Delete removes the whole subtree; and `IScene::GetParent` was added. Found along the way: a `game.dll` hot reload that failed while the linker was still writing threw the running game and its state away, and a Windows file dialog could move the working directory the cooked assets were resolved against — both fixed and tested.

### Project Layout additions

```
/
├── shared/
│   └── include/
│       ├── nox_scene.hpp          # NOX_SCENE_VERSION, SceneResult
│       ├── scene_serializer.hpp   # Save/Load to string or file (no nlohmann in the header)
│       ├── scene_assets.hpp       # EnsureLoaded — loads assets a scene references
│       ├── render_system.hpp      # Draws every entity with a MeshComponent
│       └── physics_sync.hpp       # Entity ↔ Jolt body lifetime + transform sync
│
├── engine/
│   └── core/
│       └── src/
│           └── systems/          # engine.systems.objects — editor + tests only, never game.dll
│               ├── scene_serializer.cpp
│               ├── scene_assets.cpp
│               ├── render_system.cpp
│               └── physics_sync.cpp
│
├── editor/
│   └── src/
│       └── play_controller.cpp/.hpp   # Edit / Play / Paused state machine + snapshot
│
├── game/
│   └── assets/
│       └── scenes/
│           └── default.noxscene       # checked in — replaces GameModule::Init's hardcoded setup
│
└── tests/
    ├── support/
    │   ├── stub_renderer.hpp          # RecordingRenderer — the shared IRenderer fake
    │   └── cooked_files.hpp           # write minimal cooked files for registry tests
    └── systems/
        ├── test_scene_serializer.cpp
        ├── test_render_system.cpp
        └── test_physics_sync.cpp
```

---

## Phase 15 — Scene View Tools ✅

The editor can load, edit and save scenes, but selection and transforms only happen through the Scene Tree and Inspector. This phase turns the viewport into a real scene view: split editor and game views, select by clicking, move objects with gizmos, see the selection highlighted — and moves debug rendering into a dedicated showcase scene.

**Order and why.** Picking, gizmos and the outline all build on each other and are editor-only tools that belong in the scene view. The view split therefore comes first, so those tools are built in the right panel instead of being moved later. Mouse capture is a small, isolated quick win done before everything else. The debug showcase scene is independent of the rest and goes last.

### Step 1 — Hide and lock the mouse during camera fly ✅
- [x] While the right mouse button is held in the viewport: hide the cursor and keep it at the position where the drag started
- [x] Drive the camera from raw mouse deltas (`WM_INPUT` / Raw Input), not cursor movement, so rotation doesn't stop at the screen edge
- [x] On release: restore the cursor at the original position and make it visible again
- [x] Also release on focus loss (Alt+Tab, a modal popup) so the cursor can never get stuck hidden
- [x] Tell ImGui not to change the cursor while flying (`ImGuiConfigFlags_NoMouseCursorChange` for the duration)

**Milestone:** holding RMB flies the camera with no visible cursor and unlimited rotation; releasing puts the cursor back where it was.

### Step 2 — Scene view and game view panels ✅
- [x] **Renderer views** (A): `IRenderer::CreateView / DestroyView / ResizeView / ViewNeedsResize / BeginView / EndView / CopyViewSRVTo`. Each view is a `RenderView` (colour + depth + per-frame command list); `DEFAULT_VIEW` is created in `Init` and backs the legacy `*Offscreen` calls. `SetCamera` applies to the open view; `DrawMesh` / `DrawDebugLines` outside a view are ignored. The debug-line budget is per frame, shared by all views. `BeginView` twice for one view in a frame is refused (allocator reset hazard).
- [x] **Camera component** (B): `CameraDesc { fovYDegrees, nearPlane, farPlane, primary }`, `IScene::SetCamera / GetCamera / GetPrimaryCamera(&count)` (lowest EntityID among primaries wins). Saved as an optional `"camera"` key in `.noxscene` (no version bump). Inspector section with Add / Remove, Primary checkbox and warnings for several or no primary cameras. `camera_math.hpp` (header-only): `CameraMath::ViewFromWorld` (camera looks down local −Z, +Y up, scale removed) and `CameraMath::Projection`.
- [x] **Panels** (C): the old Viewport is now the **Scene** view (`SceneViewPanel`, editor camera, mouse lock, debug draw, labels, Play toolbar) rendering into `DEFAULT_VIEW`. New **Game** view (`GameViewPanel`) renders the primary camera into its own view (ImGui SRV slot 2), docked as a tab next to Scene; shows "No camera in scene" without one; skipped while closed or a hidden tab. Play brings the Game tab to the front and both views get the play-mode border.
- [x] Editor-only rendering (debug draw and labels) goes to the Scene view only; `debugDraw->Render(dt)` runs exactly once per frame
- [x] Debug rendering in the Game view: a "Debug" checkbox in the Game view's toolbar (off by default). `IDebugDraw::Render(dt)` is split into `Draw()` (per view, no ageing, snapshots labels) and `Advance(dt)` (once per frame, after the last view), so one-frame shapes reach both views and timed shapes age once. Labels in both views use `PanelUtils::DrawDebugLabels` with that view's matrices
- [x] `ViewportPanel` renamed to `SceneViewPanel` (`scene_view_panel.hpp/.cpp`, `EditorUI::sceneView`, `GetSceneViewSize`) — housekeeping

**Milestone:** both panels are docked side by side; moving the editor camera changes only the Scene view, and the Game view shows the scene through the scene's camera entity.

### Step 3 — Entity picker ✅
- [x] Object-space bounds per mesh: computed in `D3D12Renderer::UploadMesh` (every load and hot reload passes through it), read with `IRenderer::GetMeshBounds(handle, min, max)` — no `.noxmesh` format change
- [x] `editor/src/picking.hpp/.cpp` (pure, no ImGui or renderer): `Picking::RayFromViewport(ndc, view, proj)` unprojects the near and far plane; `Picking::IntersectAABB` slab test; `Picking::PickEntity(scene, ray, boundsFn)` tests each mesh entity in its LOCAL space (ray through the inverse world matrix, direction not renormalised so t stays a world distance) — boxes follow rotation and scale exactly; zero-scale entities and unloaded meshes are skipped
- [x] Scene view: left press + release on the image without dragging (ImGui drag threshold), not while flying; NDC from the letterboxed image rect, so the black bars never pick; the ray uses the matrices the view was rendered with
- [x] `SceneViewPanel::onEntityPicked` → `SceneTreePanel::SetSelected`; empty space clears the selection
- [x] `tests/systems/test_picking.cpp`: ray-vs-box (hit, miss, behind, inside, parallel), viewport ray (centre, directions, project → unproject), entities (closest of two, scale, rotation, children, skipped entities)
- [ ] Later: expand the Scene Tree to reveal a picked child; ray-vs-triangle or GPU ID-buffer picking for overlapping/hollow meshes

**Milestone:** clicking an object in the Scene view selects it in the Scene Tree and Inspector.

### Step 4 — Gizmos (ImGuizmo) ✅
- [x] ImGuizmo from vcpkg (`imguizmo`, `find_package(imguizmo)`, `imguizmo::imguizmo` on the editor); `ImGuizmo::BeginFrame()` right after `ImGui::NewFrame()` in `EditorUI::BeginFrame`
- [x] Drawn over the letterboxed Scene view image with the matrices it was rendered with (`mat4` is row-major for row vectors: the memory layout ImGuizmo expects)
- [x] `SceneGizmo` (`editor/src/scene_gizmo.hpp/.cpp`) owns the gizmo: state, snap steps, `Manipulate`, `DrawControls`, shortcuts; the only file that includes `<ImGuizmo.h>`. Knows nothing about panels or selection
- [x] Move / Rotate / Scale buttons and the World / Local toggle live in the Scene view's play toolbar, right-aligned (`PlayToolbar::Draw(play, trailing, width)`); W / E / R while the view is hovered and not flying (WASD fly keys don't switch modes); World / Local toggle — scale is always local
- [x] Hold Ctrl to snap: 0.5 units, 15 degrees, 0.1 scale
- [x] Handedness: ImGuizmo assumes a right-handed view (camera looks down −Z); ours is D3D left-handed. `Manipulate` passes `view × D` and `D × proj` with `D = diag(1, 1, −1, 1)` — the product is unchanged, but ImGuizmo sees the correct camera facing, so the rotation rings' visible halves match the grabbable part
- [x] A press on a handle or the toolbar never picks (`ImGuizmo::IsOver/IsUsing`, `ImGui::IsAnyItemHovered`); handles are disabled while flying
- [x] World → local: `local = world * inverse(parentWorld)`, then `Math::DecomposeTRS` (new, the inverse of `Math::TRS`; gimbal-safe; tested); only the field the operation changes is written back
- [x] Edits go through `SceneViewPanel::onTransformEdited` → `SceneDocument::MarkDirty` and `PlayController::OnTransformEdited` (same as the Inspector)
- [ ] Known limit: a child under a parent with rotation AND non-uniform scale has a sheared world matrix; decomposing it loses the shear (same limitation as most engines)

**Milestone:** a selected object can be moved, rotated and scaled in the Scene view; the Inspector shows the new values and the scene is marked unsaved.

### Step 5 — Selection outline ✅
- [x] `IRenderer::DrawOutline(meshes, worldMatrices, count, OutlineStyle)` between `BeginView`/`EndView`, after the scene; `OutlineStyle { color, widthPixels, hiddenAlpha }`
- [x] Mask + edge technique: each view has an R8G8 mask (same size, SRV at `MAX_TEXTURES + view` in the texture heap). Mask pass reuses the mesh root signature and **the mesh VS bytecode** (bit-identical depth, so LESS_EQUAL against the scene depth has no z-fighting): R = visible parts (depth-tested, no write), G = the whole silhouette (no depth). Edge pass: full-screen triangle, every pixel outside the silhouette searches a disc of `widthPixels` in the mask; alpha-blended outline colour, dimmed by `hiddenAlpha` where the selection is behind other geometry. Constant pixel width at any distance
- [x] `SelectionOutline` (`editor/src/selection_outline.hpp/.cpp`): the selected entity plus all descendants with a loaded mesh, drawn as one outline; called in the Scene view only, before debug lines. Theme accent, 2 px × DPI scale
- [x] `tests/systems/test_selection_outline.cpp`: nothing selected, single entity, whole hierarchy, skipped entities, one outline call per selection
- [ ] Later: outline colour / width in editor settings; hover highlight and multi-select reuse `DrawOutline`

**Milestone:** the selected entity has a clean accent-coloured outline in the Scene view only.

### Step 6 — Debug-draw showcase scene ✅
- [x] Marker component `DebugShowcaseComponent` (scene module; one `bool` member because the registry's `AddComponent` returns a reference, which EnTT doesn't give for empty tag types)
- [x] `IScene::SetDebugShowcase(id, enabled)`, `HasDebugShowcase(id)`, `FindDebugShowcase()` (lowest EntityID if several)
- [x] Saved as an optional `"debugShowcase": true` entity key — written only when set, no format version bump; a non-boolean rejects the file
- [x] Inspector: "Debug Showcase" section (closed by default) with Add / Remove and a warning when another showcase entity is used instead
- [x] The demo moved out of `game.dll` into the editor: `DebugShowcase` (`editor/src/debug_showcase.hpp/.cpp`, a member of `EditorUI`). It exercises the engine's debug drawing — an editor tool, not gameplay — so it now also runs in Edit mode. `main.cpp` calls `ui.debugShowcase.Update(scene, debugDraw, dt)` in the Scene view right before `debugDraw->Render(dt)`. It draws only when `FindDebugShowcase()` finds an entity, with every station laid out relative to that entity's world position (movable with the gizmo); the ring / arc / arrow still follow the entity named "Box". `GameModule` no longer draws anything
- [x] `game/assets/scenes/debug_showcase.noxscene`: created in the editor (open `default.noxscene`, select or create an entity at the floor's centre, Inspector > Debug Showcase > Add, add a Camera if there is none, File > Save As)
- [x] Tests: component set / has / remove / find (`test_scene.cpp`), round trip, no key when unset, `false`, rejection (`test_scene_serializer.cpp`)

**Milestone:** opening the showcase scene shows every debug-draw primitive; other scenes show none.

*Later:* this is the smallest form of per-scene behaviour. If more scene-specific logic appears, it can grow into a general "scene script" component that names which game system to run.

### Housekeeping after Phase 15 ✅
- [x] **Renderer frame safety.** `m_frameInFlight` was declared but never set, so the documented "no uploads mid-frame" check never ran. Checking the real call paths showed the contract itself was wrong: editor actions (File > Open, the Inspector's mesh picker) run inside `EditorUI::BeginFrame`, i.e. between `BeginFrame` and `EndFrame`. Now:
  - `m_frameInFlight` is set in `BeginFrame` and cleared at the end of `EndFrame`
  - `UploadMesh` / `UploadTexture` are allowed at any time — each upload executes and is waited for before it returns, so it finishes before the frame's lists are submitted (contract comments corrected)
  - `DestroyMesh` / `DestroyTexture` mid-frame are **deferred** to the end of `EndFrame` (`pendingDestroy` flag, slot not reused, skipped by later draws this frame) — freeing a resource that already-recorded lists reference would hang the device
  - `Resize`, `CreateView`, `ResizeView`, `DestroyView` mid-frame are refused with a log line
- [x] `ViewportPanel` → `SceneViewPanel` (files, class, `EditorUI::sceneView`, `GetSceneViewSize`)
- [x] Check the gizmo rotation direction on X, Y and Z after the handedness fix (manual)
- [x] Completion recorded: **Phase 15 complete on 2026-09-30** (commit: `_fill in_`)

### Notifications for this phase
Following the [notification checklist](#checklist-for-new-features):
- Game view with no camera → message in the panel (visible, so no toast)
- Old `.noxscene` / `.noxmesh` versions after the format bumps → covered by the existing Load failed / Cook failed toasts
- Gizmo edits during play mode → no toast (visible), same as the Inspector
- ImGuizmo or outline shader failing to initialise → Warning toast, feature disabled

---

## Roadmap

Agreed order after Phase 15 (2026-09-30). Each item builds on the one before it.

1. **Phase 16 — Static analysis in CI.** Done before the large refactor below, because a big mechanical change is exactly where silent regressions slip in.
2. ✅ **Phase 17 — Component system & reflection** *(complete 2026-10-05, see the Phase 17 section)*. One phase, designed together. Reflection describes a component (fields, types, metadata such as "this `AssetID` must be a Mesh"); a type-erased component registry lets both the engine and `game.dll` register components without touching engine code. Makes the serializer, the Inspector and `game.dll` hot reload generic. Design points:
- Stable, explicit component names (`"nox.Transform"`, `"game.Health"`) hashed for identity — never EnTT's default `type_id` across DLLs. The same name is the `.noxscene` key.
- Hot reload: serialize game-owned components through reflection before `game.dll` unloads, re-register and restore after reload (fields matched by name).
- Migrate the existing components one at a time; keep the `.noxscene` v1 loader until all are moved (format v2).
- Resolve the `GameContext` ownership item here.
3. **Phase 18 — Content Browser.** Designed 2026-10-05, see the Phase 18 section: Unreal-style browser next to the Assets panel, file and folder management, import, drag-and-drop onto fields / scene view / Scene Tree. Rendered thumbnails later, reusing the render-view path.
4. **Materials as assets.** `.mat` files with a `.meta` and UUID (Phase 17 Decision C, option C2): a new asset type in the cooker, database and watcher; `nox.Material` references a material by asset ID; existing scenes' `materials` tables migrate to files; the Content Browser gains *New Material*.
5. **Editor billboards.** Icon per component type from reflection metadata; icons are assets; picking tests billboard screen rects before mesh bounds.

---

## Phase 16 — Static Analysis in CI

**Goal:** every nightly run analyses all first-party code with MSVC `/analyze` and reports the warning count, so regressions like F2 (static-in-recursion) and F9 (row-pitch revert) are flagged the day they land.

### Design decisions
- **MSVC `/analyze` first, `clang-tidy` later.** It uses the compiler and headers the project already builds with (D3D12, Win32), needs no second toolchain, and runs from a CMake preset. `clang-tidy` (with `compile_commands.json`, which both presets already export) is a possible follow-up for modernize/readability checks.
- **A separate `analyze` preset and build directory.** `/analyze` roughly doubles compile time; normal Debug/Release builds are unaffected.
- **Controlled by one CMake option**, `NOX_STATIC_ANALYSIS` (OFF by default), applied with `add_compile_options` next to the `/W4 /WX` line. vcpkg ports are built by vcpkg and are not analysed.
- **Third-party headers are not analysed:** `/analyze:external-` combined with the existing `/external:anglebrackets`.
- **Analysis warnings never fail the build:** `/analyze:WX-` overrides `/WX` for C6xxx/C26xxx only. Normal compiler warnings stay errors.
- **Non-blocking at first.** The job reports; it doesn't gate. Once the baseline is zero (fixed or suppressed with a reason), it becomes blocking so new warnings fail the run.

### Step 1 — Build support
- [ ] `NOX_STATIC_ANALYSIS` option in the root `CMakeLists.txt` adding `/analyze /analyze:external- /analyze:WX-`
- [ ] `analyze` configure + build preset in `CMakePresets.json` (inherits `debug`, `build/Analyze`)
- [ ] Local run: `cmake --preset analyze && cmake --build --preset analyze 2>&1 | tee analyze.log`

### Step 2 — Baseline triage
- [ ] First local run: record the warning count per module here
- [ ] Fix real defects; each gets a line in this section with `file:line`
- [ ] False positives: `#pragma warning(suppress: C6xxx) // reason` on the line, never a file-wide disable
- [ ] Record the baseline count here

### Step 3 — Nightly CI job
- [ ] `static-analysis` job in `.github/workflows/ci.yml` (nightly schedule + manual trigger), `continue-on-error: true`
- [ ] Counts unique `warning C6…` / `C26…` / `C28…` / `C33…` lines (a header warning repeats per translation unit), writes the list to the job summary and uploads the log as an artifact
- [ ] Discord message includes the count, as the other stages do

### Step 4 — Make it blocking
- [ ] When the baseline reaches zero: remove `continue-on-error` and fail the job on any analysis warning
- [ ] Tick the Priority 5 item and the carried item in *Fixes & Next Steps*

**Milestone:** the nightly job analyses every first-party target, the baseline is zero, and a newly introduced analysis warning fails the run.

---

## Phase 17 — Component System & Reflection ✅

**Goal:** a component is declared once — in the engine or in `game.dll` — and from that one declaration the serializer, the Inspector, play mode and hot reload all handle it. No engine file changes when `game.dll` adds a component.

### Design decisions
- **Stable string names are identity.** Every component has an explicit name (`"nox.Transform"`, `"game.Health"`). Its FNV-1a 64-bit hash is the runtime `ComponentTypeID`, and the name itself is the `.noxscene` key. EnTT's `type_id`/`type_hash` is never used across a DLL boundary. Two registrations with the same hash is a hard error at registration time, with both names in the message.
- **Reflection is data, not codegen.** A component is described at runtime by a `ComponentInfo`: name, hash, size, alignment, flags, and an array of `FieldInfo` (name, `FieldType` tag, offset, metadata). No external parser or code generator.
- **One line per component.** A component is a plain struct plus one macro that lists its fields once:
  ```cpp
  struct Health {
      float current = 100.f;
      float max     = 100.f;
      bool  invulnerable = false;
  };
  NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)
  ```
  The macro (a FOR_EACH variadic macro, written in-house) stringifies each field name and takes its member pointer, which gives the C++ type (mapped to a `FieldType` by a trait — an unsupported type is a `static_assert`) and the offset. Default member initialisers are the defaults for *Add Component* and for fields missing on load. The name string is explicit on purpose: it is the save-file key, so renaming the C++ type must not change it.
- **Metadata is optional and separate.** Only components that need ranges, asset kinds, validation or conditional fields add a `NOX_META` block; fields are referenced by member pointer, never listed a second time:
  ```cpp
  NOX_META(CameraComponent) {
      r.Meta(&CameraComponent::fovYDegrees).Range(1.f, 179.f).Angle();
      r.Validate([](const CameraComponent& c, ValidationError& e) { /* far > near */ });
  }
  ```
  Enums use `NOX_REFLECT_ENUM(ShapeType, "Box", "Sphere", "Capsule")` (values must be 0..N-1 in order) and are saved by name, not value. Components without fields use `NOX_TAG_COMPONENT(DebugShowcase, "nox.DebugShowcase")`.
- **Macro rules.** The macros go at namespace scope, in the type's own namespace, with its unqualified name. Everything they define is `inline`, so they may sit in a header. At most 32 fields per component.
- **Per-DLL collection, explicit registration.** `NOX_COMPONENT` appends its descriptor to a list local to its own DLL through a static initialiser — it never touches the engine. Each DLL then registers its whole list in one explicit call: `RegisterAllComponents(*ctx.components, ComponentOwner::Game)` in `GameModule::Init`, and the engine's equivalent at startup. No registration runs before the registry exists, and the hot-reload order stays explicit.
- **Gameplay code stays typed.** Systems use `scene->Get<Health>(entity)`, a thin template over `GetComponentData` with the ID computed at compile time. Reflection is used by the editor, serialization and hot reload — never per frame in gameplay.
- **A closed set of field types.** `Bool`, `Int32`, `UInt32`, `Float`, `Vec3`, `Vec4`, `AssetID`, `Enum`, `FixedString` (a `char[N]`). Colours are not a separate type: a `uint32_t` (packed RGBA8) or `vec4` field gets `.Color()` metadata, because `uint32_t` can't map to two field types. The serializer and Inspector each implement these once. A type not in the list can't be reflected — add it to the list instead.
- **Field metadata** covers what the Inspector and validation need: `AssetKind` for `AssetID` fields (Mesh, Texture, …; used by the asset browser in the next roadmap item), min/max range, step, an angle flag (stored as degrees, shown as degrees), a tooltip, and `Hidden` / `ReadOnly`.
- **Engine-owned registry and storage.** `ComponentRegistry` lives in `engine.core`, reaches `game.dll` through `GameContext`, and is not owned by `game.dll`. Game components are stored by `engine.scene` in type-erased dense storage (size + alignment from `ComponentInfo`). The only code pointers into `game.dll` are the optional construct-default / destruct functions, and those are removed before the DLL unloads (see Step 6). This avoids instantiating EnTT storage templates inside `game.dll`, whose vtables would dangle after a reload.
- **Game components are plain data.** Reflected types only — no `std::string`, no owning pointers, no `std::vector`. This keeps them trivially copyable and relocatable, so storage can memcpy them and hot reload only has to go through serialization. Engine components may stay as normal EnTT components with hand-written accessors; they register the same `ComponentInfo` so serialization and the Inspector treat them identically.
- **Entity-level data stays outside components.** `name`, `parent` and `order` remain entity fields in `.noxscene`, as in v1. The scene-level `materials` array also stays where it is.
- **Format v2 alongside v1.** `.noxscene` v2 stores `components: { "nox.Transform": {…}, … }` per entity. The v1 loader stays and converts into the same intermediate `SceneData`. Saving always writes v2. Unknown component names on load are a Warning (kept as raw JSON and written back on save), not an error, so a scene survives opening in a build where a game component no longer exists.
- **Validate before touching live state, same as v1.** The reflected loader parses and checks every field (type, range, `AssetKind`) into `SceneData` before `scene->Clear()`.

### Step 1 — Reflection core ✅
- [x] `shared/include/reflection.hpp`: `FieldType`, `FieldInfo`, `FieldMeta`, `ComponentInfo`, the C++-type → `FieldType` trait, and the `NOX_COMPONENT` / `NOX_META` / `NOX_REFLECT_ENUM` macros
- [x] Per-DLL descriptor list filled by `NOX_COMPONENT` / `NOX_META`, plus `RegisterAllComponents(registry, owner)` (inline in `component_registry.hpp`, so it reads the calling DLL's list)
- [x] `shared/include/component_registry.hpp` + `engine/core/src/ecs/component_registry.cpp`: `Register`, `Unregister`, `UnregisterAllOwnedBy`, `Find(hash)`, `Find(name)`, `Find<T>()`, iteration in registration order. Fixed capacity (256), no allocation — `game.dll` calls it on the engine's instance.
- [x] FNV-1a 64 hash as `constexpr`, so a component's ID is known at compile time
- [x] Tests (`tests/core/test_reflection.cpp`, 28 cases): field names, offsets and types from `NOX_COMPONENT` on a dummy struct, `NOX_META` attaching to the right field, enum names, duplicate-name and hash-collision rejection, lookup by name and hash, unregister then re-register

### Step 2 — Registry ownership & `GameContext` ✅
- [x] `ComponentRegistry*` added to `GameContext`; `GameModule::Init` calls `RegisterAllComponents(*ctx.components, ComponentOwner::Game)`. Update the ownership comment in `game_context.hpp` to cover it (engine-owned, valid from `Init` until `Shutdown` returns).
- [x] Each registration records its owner (`Engine` or `Game`). `UnregisterAllOwnedBy(ComponentOwner::Game)` exists for the reload path. *(Owner tracking and `UnregisterAllOwnedBy` were built and tested in Step 1.)*
- [x] Resolve and tick the carried `GameContext` ownership item in *Fixes & Next Steps*
- [x] Tests: registering through the context, owner tracking, `UnregisterAllOwnedBy`
- [x] `EditorApp` owns the `ComponentRegistry`, registers the engine's components (`ComponentOwner::Engine`) before loading `game.dll`, and logs an error at shutdown if any `Game` entry survived the unload
- [x] `ScriptingModule::UnloadDLL` calls `UnregisterAllOwnedBy(ComponentOwner::Game)` before `FreeLibrary` — every path that frees `game.dll` (unload, hot-reload swap, failed `Init`) goes through it. `engine.scripting` now links `engine.core.objects`.
- [x] `game.Health` declared in `game/src/components/health.hpp` so registration is testable now; Step 7 finishes it end to end
- [x] Tests: `Scripting - component registration` (5 cases: registered as `Game`, reload replaces instead of duplicating, unload keeps engine entries, a failed stage keeps the running game's entries, `GameContext{}` without a registry still works) and the soak case *ReloadGame 200 times keeps exactly one registration per game component*

### Step 3 — Generic component access in `engine.scene` ✅
- [x] `IScene` gains `AddComponent(entity, const ComponentInfo&)`, `RemoveComponent`, `HasComponent`, `GetComponentData(entity, typeId, expectedSize)`, `GetComponentTypes`, `GetEntitiesWith`, `GetComponentLayout` and `RemoveComponentType`, plus typed wrappers `Add<T>` / `Get<T>` / `Has<T>` / `Remove<T>` for gameplay code. `AddComponent` takes the info rather than a registry lookup, so `engine.scene` doesn't depend on the registry.
- [x] Type-erased dense storage in `SceneManager`: one pool per `ComponentTypeID` (bytes + entity list + entity → slot map), swap-with-last removal. A pool stores the size, alignment and a copied name — never a pointer into the declaring DLL — so game components survive a `game.dll` reload as plain bytes. Alignment above 16 (`__STDCPP_DEFAULT_NEW_ALIGNMENT__`) is refused.
- [x] `GetComponentData` checks the caller's `sizeof(T)` against the pool, so a stale layout reads as absent instead of as garbage
- [x] `DestroyEntity` and `Clear` release generic components; `Clear` keeps pool layouts for the reload check
- [x] `DropMismatchedComponentTypes` (`shared/include/component_layout.hpp`), called by `ScriptingModule::ActivateDLL` after the new `game.dll` registers: removes every registered type whose pool layout no longer matches. Values are lost for those types until Step 6 migrates them by field name; unregistered types are left alone.
- [ ] *(→ Step 5)* Engine components answer the same generic calls. Deferred: they are still EnTT components with typed accessors, and the adapter is designed together with their migration.
- [x] Tests (`tests/modules/test_scene_components.cpp`, 15 cases): default construction, re-add keeps the value, invalid/destroyed entities, swap-removal keeps neighbours, growth to 1000 instances, destroy and clear, type and entity listing, layout mismatch, invalid and over-aligned infos, data surviving its `ComponentInfo`, `RemoveComponentType`, `DropMismatchedComponentTypes`

**Known gap until Step 4:** Play → Stop and scene save/load go through the v1 serializer, which doesn't know generic components yet, so they are cleared by Stop and not saved. Nothing uses them yet.

### Step 4a — Reflected serializer ✅
- [x] Generic components are saved per entity under an optional `components` object, keyed by component name, each field by name. An optional key, so `.noxscene` stays at version 1 until Step 5 changes the format. Encoding per `FieldType`: bool, integer, number, `[x, y, z]` / `[x, y, z, w]`, AssetID as a UUID string or `null`, enums by name, `char[N]` as a string, `uint32_t` with `.Color()` as 8 hex digits like the material tints. Fields whose `VisibleIf` is false are not written.
- [x] Reading builds each component on its default value (`construct`), reads the fields present, and checks type, range and the component's `Validate` — all inside the existing parse-then-apply transaction, so an invalid value rejects the whole file and leaves the live scene untouched. Errors name the location (`entities[3].components.game.Health.max: 0 is outside 1 to 100000`).
- [x] An unknown FIELD of a known component is skipped with a warning (the code removed it); an unknown COMPONENT is kept as raw JSON and written back on save
- [x] The serializer finds the registry through the scene: `IScene::SetComponentRegistry` / `GetComponentRegistry` (the editor sets it at startup). No serializer signature changed, so Play/Stop, Save/Open and Duplicate pick up components with no caller changes — which closes the Step 3 gap.
- [x] `IScene` unresolved components: `SetUnresolvedComponent`, `GetUnresolvedComponentCount`, `GetUnresolvedComponent`; cleared by `DestroyEntity` and `Clear`. A component that was unresolved becomes a real one the next time the scene is loaded with its type registered (also on Play → Stop).
- [x] `SceneSerializer::ResolveUnresolvedComponents(scene)` turns unresolved components into real ones for every type registered now. Needed because the editor opens the default scene *before* `game.dll` registers its components: `main.cpp` calls it right after `LoadGame`, and `EditorUI::OnGameReloaded` after every hot reload (a rebuild may add types). A component that fails validation stays unresolved, with a warning.
- [x] Tests (`tests/systems/test_scene_serializer_components.cpp`, 13 cases): exact round trip of every field type, JSON encoding, no `components` key when empty, `VisibleIf`, defaults for missing fields, unknown fields, 13 invalid-value cases (each leaves the scene untouched), unresolved kept and written back, unresolved becoming real, Duplicate, the Play snapshot round trip, unresolved bookkeeping

### Step 4b — Reflected Inspector
- [ ] Inspector: one generic `DrawComponent(info, data)` drawing every field from its `FieldType` and metadata (range, angle, colour, enum combo, tooltip, read-only, `VisibleIf`)
- [ ] *Add Component* / *Remove* driven by the registry; unresolved components listed read-only with their name
- [ ] Edits call `SceneDocument::MarkDirty`, like the existing Inspector fields

### Step 5 — Migrate the engine components

**Goal:** the six engine components — Transform, Mesh, Material, RigidBody, Camera, DebugShowcase — are described by reflection like `game.Health`. The serializer and the Inspector then have one code path for every component, the six hand-written serializer and Inspector sections go away, and `.noxscene` moves to version 2.

**What does not change:** the typed `IScene` calls (`GetWorldTransform`, `GetMesh`, `SetRigidBody`, …) stay, and stay as fast as they are. RenderSystem, PhysicsSync, the gizmo, picking and game code keep using them. This step changes how the six components are *described*, not how the engine reads them every frame.

Three decisions come first. Each lists the options considered; the recommended one is marked, and the choice is recorded here before code is written.

#### Decision A — Where engine component data lives

The generic API (Step 3) reads components through `GetComponentData(entity, typeId, size)`. Today that only reaches the pools; the six engine components are EnTT components.

| | A1. Keep EnTT storage, add a native-component table **(recommended)** | A2. Move them into the generic pools |
|---|---|---|
| How | `SceneManager` keeps a small table: type ID → `{get, add, remove, has}` function pointers, instantiated once per EnTT type (`try_get<TransformComponent>` …). Every generic call checks this table before the pools. | `TransformComponent` etc. become pool components; the typed calls read through the pools. |
| Per-frame cost | Unchanged: typed calls still use EnTT directly. | Every typed read becomes an `unordered_map` lookup (Transform is read for every entity, every frame, and recursively for world transforms). |
| Code | ~100 lines in `SceneManager`, no change to any system. | Rewrite of every typed accessor and of the hierarchy walk. |
| Two storage paths? | Yes — engine types in EnTT, game types in pools. Hidden behind the same `IScene` calls. | No — one path. |

**Recommended: A1.** The two paths are invisible to callers, and the per-frame cost of A2 lands exactly where the engine is busiest. Requirement on the six structs: the reflected struct must be the EnTT component itself (so `GetComponentData` returns a pointer straight into EnTT storage). `RigidBodyComponent { RigidBodyDesc desc; }` and `CameraComponent { CameraDesc desc; }` therefore become the `Desc` types themselves (or wrap exactly one member at offset 0, which is the same bytes); the typed `SetRigidBody` / `GetCamera` calls keep working unchanged.

Generic order: `GetComponentTypes` lists the native components first, in a fixed order (Transform, Mesh, Material, RigidBody, Camera, DebugShowcase), then the pools in creation order. That is the Inspector's section order and the order in saved files.

#### Decision B — Where the `NOX_COMPONENT` declarations live

`NOX_COMPONENT` adds a component to the list of every module that compiles it. `nox.Transform` must be registered exactly once, and never as `Game`.

| | B1. In `engine.scene`, registered by the scene **(recommended)** | B2. In a header the editor compiles |
|---|---|---|
| How | The six declarations sit in `engine/scene/src/engine_components.cpp`, next to the EnTT types. A new `IScene::RegisterComponents(ComponentRegistry&)` calls `RegisterAllComponents(registry, ComponentOwner::Engine)` *inside* `engine.scene.dll`, so it registers that DLL's list. `main.cpp` calls it once, before `LoadGame`. | The declarations sit in an editor-side header; the editor's `RegisterAllComponents(…, Engine)` (already in `main.cpp`) picks them up. |
| Where the `ComponentInfo`s live | In `engine.scene.dll`, which is loaded for the editor's whole lifetime. | In `editor.exe`. |
| Risk of double registration | `game.dll` never compiles `engine/scene/src`. | Anything else including the header registers them again. |
| Description next to the data | Yes — same module as the EnTT types. | No — described in one module, stored in another. |

**Recommended: B1.** It keeps the description next to the storage it describes, and `game.dll` cannot reach the file.

Consequence for the tests: `engine.scene.objects` is linked into `engine.tests` and `engine.soak`, so their component lists also gain the six `nox.*` components. `test_reflection.cpp` counts `registered == 4` — it changes to look up its own `test.*` components by name instead of counting everything.

Game code that wants an engine component generically (`scene->Get<T>`) would need `NoxComponentName` visible; it doesn't need it now (the typed calls exist), so the engine types stay out of `shared/include`.

#### Decision C — The Material component

`MaterialComponent { MaterialHandle handle; uint32_t tintOverride; }` stores a **runtime handle** into `MaterialRegistry` — something reflection can't save on its own. v1 files save it as an index into the file's `materials` table, which is built while saving.

| | C1. A `.Material()` field flag **(recommended)** | C2. Materials get a permanent ID | C3. Leave Material hand-written |
|---|---|---|---|
| How | A `uint32_t` field (a `MaterialHandle`) with `.Material()` metadata, the same way `.Color()` marks a packed colour — `MaterialHandle` is a `uint32_t` alias, so a separate field type couldn't tell them apart. The serializer writes it as an index into the file's `materials` table — exactly what v1 does today — and the Inspector draws a combo of the `MaterialRegistry`, like the Material section does. | Materials become assets with a UUID (`.mat` files with `.meta`); components store the ID like `AssetID`. | Material keeps its own serializer and Inspector code; the other five migrate. |
| Work | Small: one branch in the `UInt32` case of each `switch` (write, read, Inspector). | Large: a new asset type in the cooker, the database, the watcher and the Materials panel. | None now. |
| Game components | Can reference materials too (e.g. a weapon trail's material). | Same. | No. |
| Leaves special cases | None. | None. | One component the generic paths skip. |

**Recommended: C1.** It reuses the existing `materials` table and the existing Material combo; the file layout of materials doesn't change. C2 is the better long-term model and fits the asset browser (roadmap item 3) — it can replace C1 later without touching components, because only the `.Material()` field's read/write would change.

#### `.noxscene` version 2

```json
{
  "format": "noxscene",
  "version": 2,
  "materials": [ { "name": "Grid", "texture": "e40e…", "tint": "FFFFFFFF" } ],
  "entities": [
    {
      "name": "Box", "parent": -1, "order": 1,
      "components": {
        "nox.Transform": { "position": [0.0, 5.0, 0.0], "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0] },
        "nox.Mesh":      { "mesh": "50f43bc6-…" },
        "nox.Material":  { "material": 1, "tintOverride": "FFFFFFFF" },
        "nox.RigidBody": { "shape": "Box", "motion": "Dynamic", "halfExtents": [0.5, 0.5, 0.5], "mass": 1.0 },
        "game.Health":   { "current": 80.0, "max": 100.0, "invulnerable": false }
      }
    }
  ]
}
```

- `name`, `parent`, `order` stay entity fields; `materials` stays top-level.
- Every entity has `nox.Transform` (required). A v2 file without it is rejected.
- Enums are saved by their reflected names (`"Box"`, `"Dynamic"`), not the v1 lowercase strings.
- **Loading:** version 1 and 2 are both accepted. The v1 parser stays and fills the same `SceneData`; v1 keys (`transform`, `mesh`, `material`, `rigidbody`, `camera`, `debugShowcase`) are converted into the corresponding `nox.*` components. Saving always writes version 2. Opening and saving a v1 scene is the upgrade path; no converter tool.
- `NOX_SCENE_VERSION` becomes 2; the reader accepts `1..NOX_SCENE_VERSION`.

#### Editor behaviour the generic Inspector must keep

The hand-written sections do things beyond drawing fields. Each survives as a small per-type **editor extension** (`editor/src/component_extensions.cpp`): a table from component name to optional hooks, used by the generic Inspector. Game components can get entries too.

| Component | Hook | Behaviour kept |
|---|---|---|
| `nox.Transform` | `required` | No ✕ button, not in *Add Component* |
| `nox.Transform` | `onEdited` | While playing: `PlayController::OnTransformEdited` (teleport the body) |
| `nox.Mesh` | — | Mesh `Request` on pick is already done by the generic `AssetID` field (Step 4b) |
| `nox.Material` | `drawAfter` | "texture asset no longer exists" warning |
| `nox.RigidBody` | `editableWhilePlaying = false` | Disabled while playing, with "Stop playing to change rigidbodies" |
| `nox.RigidBody` | `drawAfter` | "Not simulated: only root entities get a physics body" |
| `nox.Camera` | `onAdded` | The first camera in the scene becomes primary |
| `nox.Camera` | `drawAfter` | Several-primaries / no-primary warnings |
| `nox.DebugShowcase` | `drawAfter` | Explanation text, several-showcases warning |

Camera's `far > near` rule moves into its `NOX_META` `Validate` (the serializer already runs it). The near/far drag bounds that keep them apart are replaced by the Validate rejection ("Not applied: far must be greater than near").

### Step 5 — Checklist (after Decisions A–C are confirmed)

**5a — Infrastructure** ✅
- [x] `.Material()` field flag (Decision C): `FieldFlags::Material` on `uint32_t` fields. Saving converts the handle into an index into the file's `materials` table (adding the material to it, as the v1 Material section does); `null` = no material or a deleted one. Loading checks the index against the table and converts it back to a handle. An unresolved component resolved later (no table at hand) accepts `null` but keeps an index unresolved. Inspector: combo of the `MaterialRegistry`, like the Material section.
- [x] `engine/scene/src/engine_components.cpp` (empty until 5b) + `IScene::RegisterComponents(ComponentRegistry&)`, which runs `RegisterAllComponents(…, Engine)` inside `engine.scene.dll` (Decision B). `main.cpp` calls it right after creating the scene — before any scene is opened and before `LoadGame` — replacing the editor-side `RegisterAllComponents` call.
- [x] `test_reflection.cpp` looks up its own components by name instead of counting the whole list
- [x] Editor extension table (`editor/src/component_extensions.hpp/.cpp`, empty until 5b) and its use in the Inspector: `required` hides the close button and the *Add Component* entry, `editableWhilePlaying = false` greys the section out while playing, `onAdded` / `onEdited` / `drawAfter` hooks
- [x] *(→ done in 5b, with `nox.Transform`)* Native-component table in `SceneManager` (Decision A)
- [x] Tests: `Material()` only on `uint32_t` (`test_reflection.cpp`); material field saved as a table index and loaded as a handle, none/deleted as `null`, out-of-range index rejected, resolving later (`test_scene_serializer_components.cpp`)

**5b — Migrate, one component per commit** (first: the native-component table from 5a; then each: register it, delete its hand-written serializer and Inspector code, run the serializer, play-controller and scene-soak tests)
- [x] Native-component table (Decision A): `NativeComponent` entries (`get` / `add` / `remove` / `list` over EnTT, plus size and alignment) defined in `engine_components.cpp`; every generic `IScene` call checks it before the pools. `GetComponentTypes` lists natives first, in table order. `RemoveComponentType` and `DropMismatchedComponentTypes` never drop a native type.
- [x] `SceneManager::RegisterComponents` registers exactly the components that have a native entry (not the module's whole list), so test executables that compile `engine.scene.objects` don't register their test components as `Engine`
- [x] `nox.Transform` — position, rotation (`Angle`), scale. Extension: `required`, `onEdited` → `PlayController::OnTransformEdited`. The hand-written Transform section is gone; the Inspector draws Engine-owned components at the top and Game-owned ones at the bottom. Until 5c the serializer skips Engine-owned components in `components` (they are still written by their v1 keys). New `ComponentRegistry::IsOwnedBy`.
- [x] Tests (`test_scene_components.cpp`, `Scene - native components`, 5 cases): registration as `Engine` and only engine components, generic data aliasing the typed transform both ways, no removal, entity listing and layout, never dropped after a reload
- [x] `nox.Mesh` — `AssetID` with `Asset(AssetType::Mesh)`; no extension (the generic asset combo `Request`s the mesh and warns about a deleted asset). A `nox.Mesh` added from the Inspector starts as "(none)": `GetMesh` now reports an invalid ID as no mesh, so rendering, asset requests and the v1 serializer (which would otherwise write an all-zero UUID the loader rejects) treat it as absent. Hand-written Mesh section removed.
- [x] `nox.Camera` — fovY (`Range(1, 179)`, `Angle`), near, far, primary; `Validate` far > near. `CameraComponent` is now `using CameraComponent = CameraDesc;` (reflection can't reach into a nested `desc` member); the typed calls are unchanged. Extension: `onAdded` (a camera added while another is primary stops being primary), `drawAfter` (several / no primary warnings). Near/far are no longer kept apart by drag bounds: an edit with far <= near is rejected ("Not applied: …"). Field names in files become the member names (`fovYDegrees`, `nearPlane`, `farPlane`) from v2. Hand-written section removed.
- [x] `nox.Material` — handle (`.Material()`), tintOverride (`.Color()`). Extension `drawAfter`: no-material / deleted-material notes and the missing-texture warning. A `nox.Material` set to "(none)" keeps the component (renders white); the v1 writer only saves assigned materials, as before. Hand-written section removed.
- [x] `nox.RigidBody` — shape and motion as enums (`NOX_REFLECT_ENUM`, saved by name), halfExtents / radius / halfHeight with `Range` and `VisibleIf` per shape, mass with `VisibleIf` motion != Static. `RigidBodyComponent` is now `using RigidBodyComponent = RigidBodyDesc;`. Extension: `editableWhilePlaying = false` (also hides it from *Add Component* while playing), `drawAfter` root-only warning. Hand-written section removed — the Inspector now has no per-component code.
- [x] Tests: registration, enum names, `VisibleIf` per shape and motion, generic ↔ typed for Material and RigidBody, all six engine components registered and listed in table order
- [x] `nox.DebugShowcase` — tag component (`NOX_TAG_COMPONENT`); extension `drawAfter`: explanation and several-showcases warning. Added and removed like any component now, instead of the section's own Add / Remove buttons. Hand-written section removed.
- [x] Tests: registration and metadata, generic ↔ typed agreement for both (including Mesh "(none)"), table order, a "(none)" mesh saving and loading (`test_scene_components.cpp`, `test_scene_serializer_components.cpp`)

**5c — Format v2** ✅
- [x] `NOX_SCENE_VERSION = 2`, new `NOX_SCENE_MIN_VERSION = 1`; the reader accepts 1 and 2, the writer always writes 2
- [x] Writer: an entity is `name`, `parent`, `order` and `components` — every component, engine ones first in the scene's order. The v1 keys are no longer written; the v1 enum-name helpers for writing are gone (v2 uses the reflected names `"Box"`, `"Dynamic"`, …). Capture no longer reads the typed calls: everything goes through `GetComponentTypes` + reflection.
- [x] Reader: the v1 keys (`transform`, `mesh`, `material`, `rigidbody`, `camera`, `debugShowcase`) are only read for version 1 files (and applied with the typed calls, as before); version 2 ignores them. A v2 entity must have a registered `nox.Transform` — missing or unresolved is a rejection, not an entity silently at the origin.
- [x] Decision for bare scenes: every `SceneManager` fills its own registry with the engine components in its constructor. `GetComponentRegistry` returns the registry set with `SetComponentRegistry` (the editor's: engine + game), otherwise that one — so tests, the soak and tools that never set a registry can still save and load.
- [x] Field names in v2 are the C++ member names: `nox.Camera` writes `fovYDegrees` / `nearPlane` / `farPlane`, `nox.Material` writes `handle` (the materials-table index)
- [x] Tests (`test_scene_serializer.cpp`, `SceneSerializer - version 2`, 6 cases): v2 has every component and no v1 keys, a v1 entity using every v1 key upgrades to an identical scene and is stable from then on, the rich scene round-trips exactly, missing `nox.Transform` rejected, v1 keys ignored in v2, engine-component validation (Validate, enum names, material index). Existing tests updated for v2 output: wrong version is now 3 / 0, the showcase marker is `nox.DebugShowcase`, a plain entity writes just `nox.Transform`, an empty `nox.Mesh` saves as `null`, and `Addable` on a bare scene offers the engine components.
- [ ] Re-save `game/assets/scenes/*.noxscene` as v2 (open + save in the editor)

### Follow-up — Components need no registration step
A component header only registers if some `.cpp` includes it, which used to mean adding an `#include` to `game_module.cpp` for every component — an easy step to forget, and the component would then silently not exist.

- [x] `game/CMakeLists.txt` globs `src/components/**/*.hpp` (`CONFIGURE_DEPENDS`, so a new or deleted header is picked up by an ordinary build) and generates `build/.../game/generated/game_components.cpp` that includes them all. `file(CONFIGURE)` only rewrites it when the list changed, so normal builds don't recompile it.
- [x] Adding a game component is now: create `game/src/components/<name>.hpp` with the struct and its `NOX_COMPONENT` line. No include, no CMake edit, no `Register` call. Subfolders work (`components/combat/hitbox.hpp`).
- [x] `game_module.cpp` no longer includes component headers; gameplay code includes a component's header only where it uses the type.
- Rule: a header in `src/components/` must be self-contained (include what it uses), since the generated file includes it on its own.
- [x] Engine components the same way: one header each in `engine/scene/src/components/` (`transform.hpp`, `mesh.hpp`, `material.hpp`, `rigidbody.hpp`, `camera.hpp`, `debug_showcase.hpp`) holding the EnTT struct and one macro. `NOX_ENGINE_COMPONENT(Type, "nox.Name", order, fields...)` is `NOX_COMPONENT` plus a native-table entry that registers itself (`engine/scene/src/native_component.hpp`); `NOX_REQUIRED_ENGINE_COMPONENT` can't be removed, `NOX_ENGINE_TAG_COMPONENT` has no fields. The `order` number (10, 20, … 60 for the existing six) replaces "position in the hand-written table" — self-registration order across files isn't stable, the Inspector and file order must be. `engine/scene/CMakeLists.txt` generates the include-everything `.cpp` like `game/`. `engine_components.cpp` is gone; `scene_manager.hpp` includes the six headers for its typed calls.
- Adding an engine component: create `engine/scene/src/components/<name>.hpp`. Typed `IScene` calls stay a separate, deliberate step — only for components another module reads every frame. The headers stay inside `engine.scene` (not `shared/include`) so `game.dll` can never compile them and register `nox.*` twice.

### Step 6 — Hot reload of game components
**Goal:** rebuilding `game.dll` while the editor runs keeps every game component's values, even when the rebuild changed the struct — fields matched by name, not by byte offset. Until now (Step 3) values survived only an unchanged layout; a changed one was dropped by `DropMismatchedComponentTypes`.

**Decision — who runs the snapshot:** the reflected JSON read/write lives in the serializer (`engine.systems.objects`, editor-side), but the reload happens inside `engine.scripting.dll`. Options: **A.** a before-unload callback on `IScripting`, so the editor snapshots with the serializer — small, and the same shape as the existing reload / reload-failed callbacks; **B.** move reflected read/write into a module both can link — cleaner long-term, a larger refactor for the same result. **Chosen: A.**

- [x] `IScripting::SetBeforeUnloadCallback`: fired in `ReloadGame` after the new DLL was staged and before the old game's `SaveState` / `Shutdown` / unload — the last moment its components are registered. Not fired on a first load, on `UnloadGame`, or when staging fails (the old game keeps running).
- [x] `SceneSerializer::SnapshotComponents(scene, owner, &snapshot)`: every component of that owner on every entity → JSON by field name (all fields, including ones `VisibleIf` hides; material fields as live handles), then `RemoveComponentType` for each of the owner's types — the bytes wouldn't match a changed struct.
- [x] `SceneSerializer::RestoreComponents(scene, snapshot)`: through the scene's current registry; fields matched by name, new fields keep their defaults, removed fields are skipped and counted, `Validate` runs. A component the new build doesn't register, or whose stored values it rejects, is kept as an unresolved component (and comes back via `ResolveUnresolvedComponents` when a later build has it). Destroyed entities are skipped.
- [x] Editor (`EditorUI`): `OnGameBeforeUnload` snapshots `ComponentOwner::Game`; `OnGameReloaded` restores, then resolves; `OnGameReloadFailed` restores too (if the old game was already unloaded, the components come back as unresolved data). `DropMismatchedComponentTypes` stays in `ActivateDLL` as a safety net — with the snapshot taken, it finds nothing to drop.
- [x] Warning toast after a reload that skipped fields or kept components unresolved, with counts; details in the Console
- [x] Tests: `SceneSerializer - hot-reload snapshot` (7 cases: a changed struct keeps values by name, hidden fields kept, a dropped component kept unresolved and restored by a later build, rejected values kept unresolved, material handles kept, destroyed entities skipped, only the requested owner); `test_scripting.cpp`: the callback fires once per reload, before the reload completes, with the old components still registered, and not on load / unload
- [x] The "field renamed" soak case is covered by the unit tests above instead: a soak reloads the same `game.dll` build, which can't change a struct between reloads. The existing *ReloadGame 200 times* soak keeps covering registration across reloads.
- [x] The "Game-owned info after Shutdown" hard assert is the Step 2 shutdown check in `main.cpp` (Error log)

### Step 7 — First real gameplay component ✅
- [x] `game.Health` (current, max, invulnerable) defined only in `game/src/components/health.hpp` — the struct, one `NOX_COMPONENT` line, and an optional `NOX_META` (ranges, tooltip, `current <= max`)
- [x] Without changing any engine or editor file, it shows in *Add Component*, edits in the Inspector, saves and loads, survives Play → Stop, and survives a hot reload with its values intact — including a reload that changed its struct (Step 6). Verified in the editor while testing Steps 4–6.

### Notifications for this phase
- [x] Hot reload dropped a field or a component → Warning toast with the counts; details in the Console (Step 6)
- [x] Adding or removing a component in the Inspector → no toast (visible); a rejected edit is shown under the component (Step 4b)
- [ ] Duplicate component name / hash collision at registration → Error toast. *Not done:* logged as an Error (`RegisterAllComponents`) but no toast — registration happens inside `game.dll`, which has no access to the editor's notifications.
- [ ] Unknown component in a loaded scene → Warning toast, once per load. *Not done:* unknown components are kept as unresolved data and shown in the Inspector as "(not registered)", but loading doesn't announce them.

### Project Layout additions
```
shared/include/
├── reflection.hpp            # FieldType, FieldInfo, ComponentInfo, NOX_COMPONENT / NOX_META
├── component_registry.hpp    # ComponentRegistry, RegisterAllComponents
└── component_layout.hpp      # DropMismatchedComponentTypes
engine/core/src/ecs/
└── component_registry.cpp
engine/scene/src/
├── native_component.hpp      # native table, NOX_ENGINE_COMPONENT
└── components/               # transform, mesh, material, rigidbody, camera, debug_showcase
editor/src/
├── component_edit.cpp/.hpp
└── component_extensions.cpp/.hpp
game/src/components/
└── health.hpp                # game.Health (first game component)
tests/core/
└── test_reflection.cpp
tests/modules/
└── test_scene_components.cpp
tests/systems/
├── test_scene_serializer_components.cpp
└── test_component_edit.cpp
```

**Milestone:** every engine component is described by reflection, scenes save as `.noxscene` v2 and v1 files still load, the Inspector has no per-component code, and `game.Health` works end to end — Inspector, save/load, play mode and hot reload — without an engine change. ✅

- [x] Completion recorded: **Phase 17 complete on 2026-10-05**. Adding a component is one header with one macro, for game components (`game/src/components/`) and engine components (`engine/scene/src/components/`) alike. Test count: 635 in `engine.tests` + 19 in `engine.soak` = 654 total (up from 549).

---

## Phase 18 — Content Browser

**Goal:** an Unreal-style Content Browser next to the existing Assets panel: browse the asset folders as a tree and a tile grid, manage files and folders (create, rename, move, delete, import), and drag assets onto Inspector fields, into the Scene view and onto Scene Tree entities. The Assets panel stays as it is (the flat list, Recook All, Clean Orphaned Files, watcher warnings).

**Out of scope (later phases):** rendered thumbnails (the first version shows a type icon and the file name; thumbnails come later through the render-view path), and materials as assets (they stay in each scene's `materials` table, edited in the Materials panel — "materials as assets" is its own roadmap item, Phase 17's Decision C option C2).

### Decisions

1. **What the browser shows.** The tree under `NOX_ASSET_SOURCE_DIR` (`game/assets`): folders, meshes (`.obj`), textures (`.png`) and scenes (`.noxscene`). `.meta` files and cooked output are never shown — a `.meta` always travels with its source. Unknown file types are hidden.
2. **One writer for the source tree.** Every file operation goes through `AssetWatcher`'s request queue and runs on the watcher thread, like `RequestMove` already does (Decision 7 of the asset pipeline). The browser never touches the disk itself; it queues a request and updates from the watcher's events. New requests: `RequestDelete`, `RequestCreateFolder`, `RequestImport` (copy in), and folder moves (one request that moves every source + `.meta` under it). Failures are logged and reported as an Error toast.
3. **Identity survives everything but delete.** Rename and move keep the `.meta`, so the UUID — and every reference in every scene — is unchanged. The browser can say so in its confirmations.
4. **Delete goes to the Recycle Bin.** There is no undo system, so delete is recoverable outside the editor: the source and its `.meta` (and, for a folder, everything in it) are sent to the Windows Recycle Bin (`IFileOperation` with `FOFX_RECYCLEONDELETE`). The confirmation lists what will go and how many entities in the **open scene** reference each asset (other scene files are not scanned). Deleted assets that are still referenced show the existing "no longer exists" warnings.
5. **Import by drag from Explorer.** Dropping `.obj` / `.png` files from Windows Explorer onto the browser copies them into the folder being shown (Windows `WM_DROPFILES` on the editor window, routed to the browser when it's hovered). A name clash gets a suffix (`crate (1).obj`); the watcher then creates the `.meta` and cooks as usual. Other file types are refused with a toast.
6. **Scenes are managed here too.** Scene files appear in the grid; double-click opens one (through the same unsaved-changes prompt as the Assets panel), *New Scene* creates an empty one in the current folder, and rename / move / delete work like any asset. The open scene can't be deleted (stop or switch first); renaming it updates the document's path.
7. **Drag-and-drop payloads.** An ImGui payload `NOX_ASSETS` carries the dragged assets' IDs and types (multi-select drags several). Drop rules:
- **Inspector `AssetID` field** → accepted only if exactly one asset of the field's `AssetKind` (`.Asset(AssetType::Mesh)`) is dragged; otherwise the field shows the drop as refused. Goes through `ComponentEdit::Commit` like any edit.
- **Scene view** → each mesh creates an entity: named after the file, `nox.Mesh` set, no material; placed where the cursor ray hits the scene (`Picking::PickEntity`, hit point = origin + direction × distance), else on the ground plane y = 0, else 10 m in front of the camera. Several meshes are placed side by side. The new entities are selected. Not while playing.
- **Scene Tree entity** → a mesh is assigned to that entity (adds `nox.Mesh` if missing). Other asset types are refused.
- **Browser folder (tree or tile)** → move there.
- Scenes can't be dropped onto the scene view or fields.
8. **Selection.** Click selects, Ctrl+click toggles, Shift+click selects a range in the grid's order. Actions and drags apply to the whole selection.

### Layout

```
┌ Content Browser ──────────────────────────────────────────────────────┐
│ [+ New ▾] [Import…]   game/assets ▸ meshes ▸ props      [🔍 search  ] │
├──────────────┬────────────────────────────────────────────────────────┤
│ ▾ assets     │  ┌────┐  ┌────┐  ┌────┐  ┌────┐                        │
│   ▸ meshes   │  │ 📁 │  │ ▲  │  │ ▲  │  │ 🖼 │                        │
│   ▸ textures │  └────┘  └────┘  └────┘  └────┘                        │
│   ▸ scenes   │  props    crate   barrel   wood                         │
│              │                                                        │
├──────────────┴────────────────────────────────────────────────────────┤
│ 3 items · 1 selected                                   tile size ━━●━ │
└───────────────────────────────────────────────────────────────────────┘
```

- **Left:** folder tree (drop target for moves; right-click: New Folder, Rename, Delete, Reveal in Explorer).
- **Top:** *New* menu (Folder, Scene), *Import…* (file dialog, same copy-in as the Explorer drop), clickable breadcrumb path, search (filters the current folder and below by name, case-insensitive).
- **Grid:** tiles with a per-type icon and the file name; folders first, then by name. Double-click: folder → enter, scene → open, mesh/texture → select it in the Assets panel. Right-click: Rename (inline), Delete, Copy UUID, Reveal in Explorer, Show in Assets panel. F2 renames, Delete deletes, Backspace goes up a folder.
- **Bottom:** item / selection count and a tile-size slider (remembered in the editor's `imgui.ini`-side settings).

### Steps

**Step 1 — Watcher requests** ✅
- [x] `RequestDelete(paths)` → Recycle Bin, source + `.meta`, folders recursively (`editor/src/recycle_bin.cpp/.hpp`, `IFileOperation`; replaceable through `AssetWatcher::SetDeleteFunction` — the tests delete permanently)
- [x] `RequestCreateFolder(path)`, folder moves through `RequestMove` (a folder source moves everything under it with its `.meta` files; a case-only rename is allowed; a move into itself is refused)
- [x] `RequestImport(externalPaths, targetFolder)` → copy with name-clash suffixes; refuses unknown extensions; an external `.meta` is never copied (every import is a new UUID)
- [x] Scene files (`.noxscene`) are managed files too: `RequestMove` / `RequestDelete` accept them (no `.meta`, no asset events)
- [x] All four requests share one queue and run in request order (create a folder, then move into it)
- [x] Each completed request is visible as normal watcher events, plus one `EVENT_ASSET_FILE_OP` (`EVENT_ID(21)`, `AssetFileOpEvent { op, succeeded, path, reason }`) per path, success or failure — the only event for folders and scenes, which the browser uses to refresh; the editor turns failures into an Error toast
- [x] Tests (`tests/assets/test_asset_watcher.cpp`): each request on a temp source tree, folder move keeps every UUID, refusals (unsafe paths, existing target, unknown type, move into itself), name-clash suffixes, request order, scene files, a failing delete

**Step 2 — Browser model (no ImGui)** ✅
- [x] `editor/src/content_browser_model.cpp/.hpp`: folder tree and folder contents from the AssetDatabase plus scene files, current folder, breadcrumb, search filter, sort order, selection (click / Ctrl / Shift)
  - Folders and scenes come from `ListSourceTree(root)`, a read-only walk (the scanner tracks neither); `Rebuild(database, listing)` takes both, so the model itself never touches the disk. The panel rebuilds on asset events and `EVENT_ASSET_FILE_OP`.
  - Current folder and selection are kept by path across a `Rebuild`; a vanished folder falls back to its nearest surviving parent, vanished tiles leave the selection.
  - Folder lookups are case-insensitive, like the file system. Search covers the current folder and below (not the folder itself) and matches folders too. Entering a folder clears search and selection; `GoUp` selects the folder it came out of.
  - Ctrl+click moves the Shift anchor (as in Explorer); Ctrl+Shift adds a range.
  - `AssetsUnder(paths)` / `ScenesUnder(paths)`: what a delete of the selection would remove.
- [x] Reference counting in the open scene for a set of asset IDs (for the delete confirmation): `CountEntityReferences(scene, materials, ids)` — generic over every reflected `AssetID` field (engine and game components) plus each entity's material texture (fields flagged `.Material()`); one count per entity per ID
- [x] Tests (`tests/systems/test_content_browser_model.cpp`)

**Step 3 — The panel** ✅
- [x] `editor/src/panels/content_browser_panel.cpp/.hpp`: layout above, type icons (ImGui-drawn shapes for now, no icon assets yet), inline rename, context menus, keyboard shortcuts, confirmations, New Folder / New Scene, opening scenes
  - Rebuilds the model in `Tick` when an asset event or `EVENT_ASSET_FILE_OP` arrived, and every 2 s as a fallback (folders and scenes made in Explorer send no event). Navigation is applied after the frame's item loops, so the tile list never changes under a loop.
  - Inline rename edits the tile name (a file's stem; the extension is kept) through `ContentBrowserModel::RenameTarget`; Enter or clicking away commits, Escape cancels. A refused name is a Warning toast (*Rename refused*). New Folder / New Scene pick a free name (`UniquePath`) and start renaming the new tile when it appears.
  - New Scene goes through the watcher like every other write: new `AssetWatcher::RequestCreateScene(path)` (`AssetFileOp::CreateScene`) writes the smallest file the serializer accepts (header + empty `materials` / `entities`).
  - The open scene: delete is refused in the confirmation (also when it is inside a selected folder). A rename or move of it — or of a folder containing it — is remembered until its `EVENT_ASSET_FILE_OP` succeeds, then `onSceneFileMoved` → new `SceneDocument::SetPath`, which keeps the unsaved state. Path helpers: `RelativeToRoot`, `RemapMovedPath`.
  - Delete confirmation: the selected items (folders with their asset / scene counts), then every asset still referenced in the open scene with its entity count.
  - Double-clicking a mesh or texture calls the new `AssetsPanel::RevealAsset` (focus, highlight, scroll, filter cleared).
  - Tile size is saved in `imgui.ini` under `[NoxContentBrowser][Settings]` through an `ImGuiSettingsHandler`.
- [x] Window menu entry; open by default, docked as a tab **next to the Console** in the bottom strip (changed from "next to the Assets panel": that column is 20% wide, too narrow for a tree + grid)
- [x] Tests: `RenameTarget`, `UniquePath`, `RelativeToRoot`, `RemapMovedPath` (`test_content_browser_model.cpp`), `RequestCreateScene` incl. loading the result (`test_asset_watcher.cpp`), `SetPath` (`test_scene_document.cpp`)

**Step 4 — Drag and drop**
- [ ] `NOX_ASSETS` payload from tiles; drop onto browser folders (move)
- [ ] Drop onto Inspector `AssetID` fields, type-checked by `AssetKind`
- [ ] Drop onto the Scene view (create entities at the hit point) and onto Scene Tree entities (assign mesh)
- [ ] Tests for the pure parts: placement (hit / ground plane / fallback) and the field type check

**Step 5 — Import from Explorer**
- [ ] `WM_DROPFILES` on the editor window → the browser's current folder when hovered; *Import…* file dialog

**Milestone:** assets and scenes are browsed, organised and imported in the Content Browser; meshes are dragged into the scene, onto entities and onto fields; nothing is lost by a delete (Recycle Bin) and no rename or move breaks a reference.

---

## Editor UI — Theme & Notifications

The editor's look and its user-facing feedback live in two small files. Every new editor feature should follow the rules below — **when adding a feature, decide which of its outcomes need a toast** (see the checklist at the end).

### Theme (`editor/src/editor_theme.cpp/.hpp`)

`nox::editor::ApplyEditorTheme(dpiScale)` is called once in `EditorUI::Init`, after `ImGui::CreateContext()` and before the font atlas is built. It:

- Loads **Segoe UI 16 px** as the default font and **Segoe UI Bold 20 px** as the title font (`GetTitleFont()`, may be `nullptr` → fall back to the default font).
- Applies the metrics (padding, rounding, borders) and the colour palette: neutral dark greys in five layers (`bg0`–`bg4`) with a single blue accent.
- Scales everything by the monitor's DPI (`ImGui_ImplWin32_GetDpiScaleForHwnd`); `GetDpiScale()` returns it for hand-sized UI.

Rules:
- **Don't hard-code colours in panels.** Use the style colours (`ImGui::GetStyleColorVec4`) so a theme change reaches every panel. Status colours (green/amber/red) are the one exception and should match the toast colours below.
- **Multiply hand-picked pixel sizes by `GetDpiScale()`.** Values from `ImGui::GetStyle()` are already scaled.
- A new font is added in `LoadFonts` only; the first font added stays the UI default.

### Notifications (`editor/src/notifications.cpp/.hpp`)

`EditorUI::notifications` is a public `Notifications` instance drawn last in `EditorUI::BeginFrame`, so toasts sit above every panel. Anything that can reach the `EditorUI` pushes a toast with one call:

```cpp
ui.notifications.Push(ToastType::Error, "Cook failed", "meshes/rock.obj - see the Console");
```

**Main thread only**, like ImGui and the `EventBus`. Work on other threads (watcher, scripting) reports through a queued event or a main-thread callback, and the toast is pushed there.

Behaviour:

| | Info | Success | Warning | Error |
|---|---|---|---|---|
| Colour (stripe + title) | accent blue | green | amber | red |
| Lifetime | 3.5 s | 3.5 s | 6 s | 8 s |

- Stack bottom-right, newest at the bottom, max 5 (oldest dropped).
- An identical toast (same type, title and message) pushed while the last one is visible merges into it with a counter (`Asset updated  x3`) — bursts don't flood the screen.
- Hover pauses the timer, click dismisses.
- **Debug > Test Toasts** shows every type, layout edge case, merge/overflow behaviour and a look-alike of every real notification. Add a look-alike there for each new notification.

### When to toast

Toasts are for outcomes the user **can't see otherwise** — things that happen in the background, or results that aren't visible on screen. The Console keeps the full log; a toast is the short headline.

- **Always toast errors and warnings** that mean something failed or a feature is silently off.
- **Toast success/info only** for background work (cooks, reloads, file changes) or to confirm something invisible (a file was written).
- **Don't toast** what the user just did and can see (selection, gizmo edits, inspector tweaks, Play/Stop), or per-item startup work (summaries only).
- **Title** is the headline (`"Scene saved"`, `"Cook failed"`); **message** is the detail — a file name, a reason, and what to do next if there's something to do.
- Keep the `Log::` call too: the toast complements the Console, it doesn't replace it.

### Current notifications

| Source | Type | Title | Wired in |
|---|---|---|---|
| File > New | Info | New scene | `EditorUI::PerformSceneAction` |
| Open (dialog / Assets panel) | Success / Error | Scene loaded / Load failed | `EditorUI::NotifySceneOpened` |
| Open, scene references deleted assets | Warning | Missing assets | `EditorUI::ReportMissingAssets` (also the startup scene, from `main.cpp`) |
| Save / Save As | Success / Error | Scene saved / Save failed | `EditorUI::Save` / `SaveAs` |
| Default scene fails at startup | Warning | Default scene not loaded | `main.cpp` |
| `EVENT_ASSET_UPDATED` | Info | Asset updated | `EditorUI::OnAssetUpdated` |
| `EVENT_ASSET_ADDED` | Info | Asset added | `EditorUI::OnAssetAdded` |
| `EVENT_ASSET_REMOVED` | Warning | Asset removed | `EditorUI::OnAssetRemoved` |
| `EVENT_ASSET_MOVED` | Info | Asset moved | `EditorUI::OnAssetMoved` |
| `EVENT_ASSET_COOK_FAILED` | Error | Cook failed | `EditorUI::OnAssetCookFailed` |
| `EVENT_ASSET_FILE_OP` (failures only) | Error | Move / Delete / Create folder / Import / Create scene failed | `EditorUI::OnAssetFileOp` |
| Content Browser rename with an invalid or taken name | Warning | Rename refused | `ContentBrowserPanel::onRefused` → `EditorUI::Init` |
| `game.dll` first load | Success / Error | Game module loaded / not loaded | `main.cpp` (`LoadGame` result) |
| `game.dll` hot reload | Success | Game module reloaded | `IScripting::SetReloadCallback` → `EditorUI::OnGameReloaded` |
| `game.dll` reload gives up / new game won't start | Error | Game module reload failed | `IScripting::SetReloadFailedCallback` → `EditorUI::OnGameReloadFailed` |
| Asset scan / watcher / pipeline fails at startup | Error / Warning | Asset scan failed, Asset hot-reload unavailable, Asset pipeline not started | `EditorUI::Init` |

Interface additions made for these:
- `EVENT_ASSET_COOK_FAILED` (`EVENT_ID(20)`) + `AssetCookFailedEvent { id, type, sourcePath }` in `asset_events.hpp`, sent from `AssetWatcher::TryCook` once per failure (the watcher only retries after the source or `.meta` changes).
- `EVENT_ASSET_FILE_OP` (`EVENT_ID(21)`) + `AssetFileOpEvent { op, succeeded, path, reason }` in `asset_events.hpp`, sent from `AssetWatcher::ReportFileOp` once per path of every Content Browser file request (Phase 18).
- `AssetRemovedEvent` carries the last known `sourcePath` (the database has already dropped the record by the time subscribers run).
- `IScripting::SetReloadFailedCallback(ReloadFailedCallback, void*)` — `void(*)(void* userData, const char* reason)`, fired on the main thread. `SetReloadCallback` still only fires on successful *re*loads, not the first `LoadGame`.

### Checklist for new features

When adding an editor feature, a module, or an asset/event type:

1. List its failure modes. Each one the user wouldn't notice on screen gets a **Warning** or **Error** toast with a reason and, if possible, the fix.
2. If it does work in the background or writes to disk, add a **Success/Info** toast for the result — unless it can fire in bursts, in which case rely on merging or push one summary.
3. Work off the main thread reports through a queued event or main-thread callback; the toast is pushed there.
4. Add a look-alike to **Debug > Test Toasts > Editor Events**.
5. Add a row to the *Current notifications* table above.
6. Use theme colours and `GetDpiScale()` for any new UI.

---

## Asset Pipeline Architecture

> **Updated by Phase 13:** cooked files are now named `<uuid>.noxmesh` / `<uuid>.noxtex`, each source has a committed `.meta` holding its permanent `AssetID`, both headers carry that ID (32 bytes, `NOX_MESH_VERSION` 3, `NOX_TEX_VERSION` 2), registries and events use `AssetID` instead of paths, and the watcher is built on `AssetScanner` with `UPDATED` / `ADDED` / `REMOVED` / `MOVED` events. The sections below describe the Phase 10 design and are kept for history; see Phase 13 for the current pipeline.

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

**Milestone:** ✅ The cube and floor display separate textures. The Inspector lists all loaded textures. Untextured meshes fall back to white. Dropping a new image into `game/assets/` cooks and hot-reloads it within one second.