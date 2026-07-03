cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Output all DLLs/EXEs to the same bin directory so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ── Shared headers (interface-only, no DLL) ────────────────────────────────
add_library(engine.interfaces INTERFACE)
target_include_directories(engine.interfaces INTERFACE
        "${CMAKE_SOURCE_DIR}/Shared/include"
)

# ── Third party ───────────────────────────────────────────────────────────
include(FetchContent)

FetchContent_Declare(
        entt
        GIT_REPOSITORY https://github.com/skypjack/entt.git
        GIT_TAG        v3.13.2
)

FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.4.11
)

FetchContent_MakeAvailable(entt doctest)

enable_testing()

# ── Platform ───────────────────────────────────────────────────────────────
add_subdirectory(engine/platform)

# ── Core ───────────────────────────────────────────────────────────────────
add_subdirectory(engine/core)

# ── Renderer ───────────────────────────────────────────────────────────────
add_subdirectory(engine/renderer)

# ── Scene ──────────────────────────────────────────────────────────────────
add_subdirectory(engine/scene)

# ── Physics ────────────────────────────────────────────────────────────────
add_subdirectory(engine/physics)

# ── Audio ──────────────────────────────────────────────────────────────────
add_subdirectory(engine/audio)

# ── Scripting (hot-reload host) ────────────────────────────────────────────
add_subdirectory(engine/scripting)

# ── Editor ─────────────────────────────────────────────────────────────────
add_subdirectory(editor)

# ── Sandbox ─────────────────────────────────────────────────────────────────
add_subdirectory(sandbox)

# ── Tests ─────────────────────────────────────────────────────────────────
add_subdirectory(tests)

# ── Game (hot-reloadable DLL — separate from engine targets) ───────────────
add_subdirectory(game)