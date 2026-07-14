cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Output all DLLs/EXEs to the same bin directory so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ── Shared headers (interface-only, no DLL) ────────────────────────────────
add_library(engine.interfaces INTERFACE
        shared/include/math.hpp
        shared/include/i_game_module.hpp
        shared/include/i_scripting.hpp
        shared/include/i_physics.hpp
        shared/include/i_audio.hpp
        shared/include/module_loader.hpp
        shared/include/game_context.hpp
        editor/src/panels/i_panel.hpp
        shared/include/nox_mesh.hpp
        shared/include/mesh_loader.hpp
        tools/cooker/src/obj_parser.cpp
        tools/cooker/src/obj_parser.hpp
        tools/cooker/src/main.cpp
        shared/include/asset_events.hpp
        shared/include/mesh_registry.hpp
        shared/include/nox_tex.hpp
        shared/include/texture_loader.hpp
        shared/include/texture_registry.hpp
        shared/include/event_queue.hpp)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/shared/include"
)

# ── Third party ────────────────────────────────────────────────────────────
find_package(EnTT CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)

enable_testing()

# ── Warning levels ─────────────────────────────────────────────────────────
add_compile_options(/W4 /WX /external:anglebrackets /external:W0)

# ── Engine modules ─────────────────────────────────────────────────────────
add_subdirectory(engine/platform)
add_subdirectory(engine/core)
add_subdirectory(engine/renderer)
add_subdirectory(engine/scene)
add_subdirectory(engine/physics)
add_subdirectory(engine/audio)
add_subdirectory(engine/scripting)

# ── Executables ───────────────────────────────────────────────────────────
add_subdirectory(editor)
add_subdirectory(sandbox)
add_subdirectory(tests)
add_subdirectory(tools/cooker)

# ── Game (hot-reloadable DLL) ──────────────────────────────────────────────
add_subdirectory(game)