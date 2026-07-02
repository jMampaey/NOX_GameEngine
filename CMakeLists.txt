cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Output directories ─────────────────────────────────────────────────────
# All DLLs and EXEs land in the same bin/ folder.
# This is critical — LoadLibrary searches the host EXE's directory first,
# so every DLL must live next to Editor.exe / Sandbox.exe.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ── Shared interface headers ───────────────────────────────────────────────
# INTERFACE means this target has no source files and produces no DLL.
# It only carries include paths — anything that links against it inherits
# the Shared/include directory automatically.
add_library(engine.interfaces INTERFACE
        game/src/game_stub.cpp
        shared/include/i_module.hpp
        shared/include/i_platform.hpp
        shared/include/i_renderer.hpp
        shared/include/i_scene.hpp
        shared/include/types.hpp)
target_include_directories(engine.interfaces INTERFACE
    "${CMAKE_SOURCE_DIR}/shared/include"
)

# ── Modules (order matters — dependencies must come first) ─────────────────
add_subdirectory(engine/platform)
add_subdirectory(engine/core)
add_subdirectory(engine/renderer)
add_subdirectory(engine/scene)
add_subdirectory(engine/physics)
add_subdirectory(engine/audio)
add_subdirectory(engine/scripting)

# ── Executables ───────────────────────────────────────────────────────────
add_subdirectory(editor)
add_subdirectory(game)
add_subdirectory(sandbox)