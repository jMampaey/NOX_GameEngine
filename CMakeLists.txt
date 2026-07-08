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
        shared/include/i_audio.hpp)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/shared/include"
)

# ── Third party ────────────────────────────────────────────────────────────
find_package(EnTT CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)

enable_testing()

# ── Warning levels ─────────────────────────────────────────────────────────
# /W4 on all targets — /WX (warnings-as-errors) added once warnings are clean
# /external:W0 suppresses warnings from vcpkg headers
add_compile_options(/W4 /external:anglebrackets /external:W0)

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

# ── Game (hot-reloadable DLL) ──────────────────────────────────────────────
add_subdirectory(game)