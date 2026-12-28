# cmake/game_dir.cmake
#
# ── Which game this build is for ───────────────────────────────────────────
# Nox builds one game: the folder NOX_GAME_DIR. The default is the sample
# project in this repository (game/). For a game in a folder of its own, use a
# build folder of its own as well:
#
#   cmake --preset debug -B build/MyGame-Debug -DNOX_GAME_DIR=C:/Programming/MyGame
#
# (-B wins over the folder in the preset). The game folder needs:
#   CMakeLists.txt        nox_add_game(), which builds src/ into game.dll
#   project.noxproject    the project settings
#   assets/scenes/        the scenes; the other assets go anywhere in assets/
#
# Sets for the rest of the build:
#   NOX_GAME_DIR          the folder, absolute, '/' only, no trailing slash
#   NOX_GAME_IS_SAMPLE    ON for the sample. The tests and the engine package
#                         only exist then: Nox's tests use the sample's code,
#                         and an engine package must never hold another game.

set(NOX_SAMPLE_GAME_DIR "${CMAKE_SOURCE_DIR}/game")
set(NOX_GAME_DIR "${NOX_SAMPLE_GAME_DIR}" CACHE PATH "Folder of the game to build (default: the sample project)")

# One spelling of a path, so two of them can be compared: a relative path
# counts from the repository, and Windows ignores upper and lower case
function(nox_clean_path out path)
    file(TO_CMAKE_PATH "${path}" path)
    cmake_path(ABSOLUTE_PATH path BASE_DIRECTORY "${CMAKE_SOURCE_DIR}" NORMALIZE)
    string(REGEX REPLACE "/+$" "" path "${path}")
    set(${out} "${path}" PARENT_SCOPE)
endfunction()

function(nox_same_path out a b)
    file(REAL_PATH "${a}" a)
    file(REAL_PATH "${b}" b)
    if(CMAKE_HOST_WIN32)
        string(TOLOWER "${a}" a)
        string(TOLOWER "${b}" b)
    endif()
    if("${a}" STREQUAL "${b}")
        set(${out} ON PARENT_SCOPE)
    else()
        set(${out} OFF PARENT_SCOPE)
    endif()
endfunction()

nox_clean_path(NOX_GAME_DIR "${NOX_GAME_DIR}") # a normal variable from here on; it hides the cached one
nox_same_path(NOX_GAME_IS_SAMPLE "${NOX_GAME_DIR}" "${NOX_SAMPLE_GAME_DIR}")

# Checked here, because a missing file would otherwise only show up as an
# unclear error halfway through the build
foreach(needed IN ITEMS CMakeLists.txt project.noxproject assets/scenes)
    if(NOT EXISTS "${NOX_GAME_DIR}/${needed}")
        message(FATAL_ERROR "NOX_GAME_DIR is not a Nox game: there is no ${NOX_GAME_DIR}/${needed}\n"
                "Set it to the folder of a game, for example -DNOX_GAME_DIR=C:/Programming/MyGame, "
                "or go back to the sample project with -UNOX_GAME_DIR.")
    endif()
endforeach()

# bin/ holds one game.dll, one assets/ and one scenes/, and nothing removes the
# files of the game before. So a build folder belongs to the game it started with.
if(DEFINED CACHE{NOX_BUILD_GAME_DIR})
    nox_same_path(same_game "${NOX_BUILD_GAME_DIR}" "${NOX_GAME_DIR}")
    if(NOT same_game)
        message(FATAL_ERROR "This build folder is for the game in ${NOX_BUILD_GAME_DIR}, not for ${NOX_GAME_DIR}\n"
                "Use another build folder, for example: "
                "cmake --preset debug -B build/MyGame-Debug -DNOX_GAME_DIR=${NOX_GAME_DIR}\n"
                "To keep this one for its own game, configure it once with "
                "-DNOX_GAME_DIR=${NOX_BUILD_GAME_DIR}")
    endif()
endif()
set(NOX_BUILD_GAME_DIR "${NOX_GAME_DIR}" CACHE INTERNAL "The game that this build folder is for")

if(NOT NOX_GAME_IS_SAMPLE)
    message(STATUS "Nox: building the game in ${NOX_GAME_DIR} (no tests, no engine package)")
endif()