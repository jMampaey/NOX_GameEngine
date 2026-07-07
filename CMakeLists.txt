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

FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        docking
)

FetchContent_MakeAvailable(entt doctest imgui)

# ── ImGui static lib ───────────────────────────────────────────────────────
# ImGui has no CMakeLists.txt — we compile it as a static lib ourselves
add_library(imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp"
)

target_include_directories(imgui PUBLIC
        "${imgui_SOURCE_DIR}"
        "${imgui_SOURCE_DIR}/backends"
)

target_compile_definitions(imgui PUBLIC
        IMGUI_ENABLE_DOCKING
)

target_link_libraries(imgui PUBLIC
        d3d12 dxgi d3dcompiler
)

enable_testing()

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