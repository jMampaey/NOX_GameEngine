# Root

cmake_minimum_required(VERSION 3.25)
project(Nox VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Output all DLLs/EXEs to the same bin directory so LoadLibrary finds them
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ── Licences (v0.1.0) ──────────────────────────────────────────────────────
# Nox's licence and the third-party notices go next to the executables, named
# LICENSE-*.txt like the font's licence, so the packager ships them with
# nox_game.exe (IsPackagedBinary takes every LICENSE-*.txt from the bin folder).
# configure_file re-copies them whenever the source file changes.
configure_file("${CMAKE_SOURCE_DIR}/LICENSE"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-Nox.txt" COPYONLY)
configure_file("${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-ThirdPartyNotices.txt" COPYONLY)

# ── The game ───────────────────────────────────────────────────────────────
# NOX_GAME_DIR: the sample project, or a game in a folder of its own
include(cmake/game_dir.cmake)

# Its assets' origins and licences ship too. A game without the list still
# builds, but the packager refuses it.
if(EXISTS "${NOX_GAME_DIR}/assets/ASSETS.md")
    configure_file("${NOX_GAME_DIR}/assets/ASSETS.md"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-Assets.txt" COPYONLY)
endif()

# ── Header folders ─────────────────────────────────────────────────────────
# Sources live in subfolders (shared/include/core, editor/src/panels/scene, ...)
# but are included by file name only: #include "math.hpp". Every folder that
# holds a header is on the include path, so moving a file between folders
# never touches an #include. File names must therefore stay unique within
# shared/include and within editor/src.
# CONFIGURE_DEPENDS: a new header or folder is picked up on the next build.
function(nox_header_dirs out root)
    file(GLOB_RECURSE headers CONFIGURE_DEPENDS "${root}/*.hpp" "${root}/*.h")
    set(dirs "${root}")
    foreach(header IN LISTS headers)
        get_filename_component(dir "${header}" DIRECTORY)
        list(APPEND dirs "${dir}")
    endforeach()
    list(REMOVE_DUPLICATES dirs)
    set(${out} ${dirs} PARENT_SCOPE)
endfunction()

# ── Shared headers (interface-only, no DLL) ────────────────────────────────
# engine.interfaces exposes headers that cross DLL boundaries — interfaces,
# math types, shared resource types, and the event system.
#   core/        types, math, log, file and module helpers
#   interfaces/  the module interfaces (i_*.hpp) and GameContext
#   reflection/  components: reflection, registry, layout, entity UUIDs
#   assets/      asset IDs, .meta, cooked file formats, asset events
#   resources/   runtime registries and loaders (meshes, textures, materials)
#   events/      the event bus
#   systems/     scene-wide systems shared by the editor and game.exe
#   settings/    settings, project settings, input bindings
# Rules:
#   - Only headers that are genuinely cross-module belong here
#   - Editor-private headers go in editor/src
#   - Source files (.cpp) must never appear here; INTERFACE libraries don't compile them
file(GLOB_RECURSE NOX_SHARED_HEADERS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shared/include/*.hpp")
add_library(engine.interfaces INTERFACE ${NOX_SHARED_HEADERS})
nox_header_dirs(NOX_SHARED_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/shared/include")
target_include_directories(engine.interfaces INTERFACE ${NOX_SHARED_INCLUDE_DIRS})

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

# ── Documentation (Doxygen) ────────────────────────────────────────────────
# Adds the engine.docs target (not part of ALL, so normal builds stay fast).
# Skipped with a status message when Doxygen isn't installed. Run: nox docs
include(cmake/docs.cmake)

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
if(NOX_GAME_IS_SAMPLE) # the tests compile and load the sample's code
    add_subdirectory(tests)
endif()
add_subdirectory(tools/cooker)

# ── Game (hot-reloadable DLL) ──────────────────────────────────────────────
include(cmake/nox_add_game.cmake)
# The binary dir is spelled out: CMake needs that for a folder outside the repo
add_subdirectory("${NOX_GAME_DIR}" "${CMAKE_BINARY_DIR}/game")
if(NOT TARGET game)
    message(FATAL_ERROR "${NOX_GAME_DIR}/CMakeLists.txt has no target named 'game'. "
            "It needs one line: nox_add_game()")
endif()

# ── Standalone runtime (Phase 22): runs the game without the editor ───────
add_subdirectory(runtime)