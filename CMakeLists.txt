# Root

cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Output all DLLs/EXEs to the same bin directory so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ── Shared headers (interface-only, no DLL) ────────────────────────────────
# engine.interfaces exposes headers that cross DLL boundaries — interfaces,
# math types, shared resource types, and the event system.
# Rules:
#   - Only headers that are genuinely cross-module belong here
#   - Editor-private headers (i_panel.hpp) go in the editor target only
#   - Source files (.cpp) must never appear here; INTERFACE libraries don't compile them
add_library(engine.interfaces INTERFACE
        shared/include/math.hpp
        shared/include/i_game_module.hpp
        shared/include/i_scripting.hpp
        shared/include/i_physics.hpp
        shared/include/i_audio.hpp
        shared/include/i_platform.hpp
        shared/include/i_input.hpp               # Phase 28: input actions
        shared/include/input_bindings.hpp        # Phase 28: bindings as text (project settings)
        shared/include/module_loader.hpp
        shared/include/game_context.hpp
        shared/include/nox_mesh.hpp
        shared/include/mesh_loader.hpp
        shared/include/asset_events.hpp
        shared/include/mesh_registry.hpp
        shared/include/nox_tex.hpp
        shared/include/texture_loader.hpp
        shared/include/texture_registry.hpp
        shared/include/event_bus.hpp
        shared/include/event_queue.hpp
        shared/include/material_registry.hpp
        shared/include/i_debug_draw.hpp
        shared/include/log.hpp
        shared/include/resource_registry.hpp
        shared/include/asset_id.hpp
        shared/include/asset_meta.hpp
        shared/include/event_payload.hpp
        shared/include/file_utils.hpp
        shared/include/nox_scene.hpp
        shared/include/scene_serializer.hpp
        shared/include/scene_assets.hpp
        shared/include/render_system.hpp
        shared/include/physics_sync.hpp
        shared/include/reflection.hpp            # Phase 17: component reflection
        shared/include/component_registry.hpp
        shared/include/component_layout.hpp
        shared/include/play_session.hpp          # Phase 22: shared by the editor and game.exe
        shared/include/project_settings.hpp
        shared/include/engine_host.hpp)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/shared/include"
)

# ── Third party ────────────────────────────────────────────────────────────
find_package(EnTT CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)      # Scene view gizmos (Phase 15, Step 4)
find_package(nlohmann_json CONFIG REQUIRED) # .meta files (Phase 13), scene files (Phase 14)

enable_testing()

# ── Warning levels ─────────────────────────────────────────────────────────
add_compile_options(/W4 /WX /external:anglebrackets /external:W0)

# ── Static analysis (Phase 16) ─────────────────────────────────────────────
# MSVC /analyze on first-party code only. Enabled by the "analyze" preset.
#   /analyze:external-  skip headers included with <> (third party, see /external above)
#   /analyze:WX-        analysis warnings (C6xxx/C26xxx) never fail the build, even with /WX
#   /analyze:stacksize  C6262 threshold 64 KB instead of the 16 KB default. EventBus (~17 KB)
#                       and the registries (~13 KB) are deliberate fixed-size value types;
#                       64 KB still flags a genuinely oversized frame (1 MB default stack).
option(NOX_STATIC_ANALYSIS "Run MSVC /analyze on first-party code" OFF)
if(NOX_STATIC_ANALYSIS)
    if(NOT MSVC)
        message(FATAL_ERROR "NOX_STATIC_ANALYSIS requires MSVC")
    endif()
    add_compile_options(/analyze /analyze:external- /analyze:WX- /analyze:stacksize 65536)
    message(STATUS "Nox: MSVC static analysis enabled")
endif()

# ── Engine modules ─────────────────────────────────────────────────────────
add_subdirectory(engine/platform)
add_subdirectory(engine/input)
add_subdirectory(engine/core)
add_subdirectory(engine/renderer)
add_subdirectory(engine/scene)
add_subdirectory(engine/physics)
add_subdirectory(engine/audio)
add_subdirectory(engine/scripting)
add_subdirectory(engine/debugdraw)

# ── Executables ───────────────────────────────────────────────────────────
add_subdirectory(editor)
add_subdirectory(tests)
add_subdirectory(tools/cooker)

# ── Game (hot-reloadable DLL) ──────────────────────────────────────────────
add_subdirectory(game)

# ── Standalone runtime (Phase 22): runs the game without the editor ───────
add_subdirectory(runtime)