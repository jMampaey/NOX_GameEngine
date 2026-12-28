# runtime/
#
# ── game.runtime (Phase 22) ───────────────────────────────────────────────
# The standalone game: runs the startup scene and game.dll with no editor.
#
# Output name nox_game.exe, not game.exe: game.dll already owns game.pdb,
# game.ilk and game.lib in the same bin/ folder, and an exe called "game"
# would overwrite them.
#
# Rule: nothing editor-only may end up in this target — no editor sources, no
# ImGui, no cooker. The check below fails the configure if one is linked.

add_executable(game.runtime)

target_sources(game.runtime PRIVATE
        src/main.cpp
)

set_target_properties(game.runtime PROPERTIES OUTPUT_NAME "nox_game")

# engine.systems.objects: EngineHost, PlaySession, RenderSystem, SceneAssets,
# the serializer and project settings. engine.core.objects: the registries.
target_link_libraries(game.runtime PRIVATE
        engine.interfaces
        engine.core.objects
        engine.systems.objects
)

# Console for now: the log is the runtime's only feedback (no toasts)
target_link_options(game.runtime PRIVATE /SUBSYSTEM:CONSOLE)

# ── No editor code in the runtime ─────────────────────────────────────────
get_target_property(NOX_RUNTIME_LINKS game.runtime LINK_LIBRARIES)
foreach(lib IN LISTS NOX_RUNTIME_LINKS)
    if(lib MATCHES "^editor$" OR lib MATCHES "imgui" OR lib MATCHES "imguizmo" OR lib MATCHES "cooker")
        message(FATAL_ERROR "game.runtime must not link '${lib}' (Phase 22: no editor code in the runtime)")
    endif()
endforeach()

# ── Runtime-loaded modules ────────────────────────────────────────────────
# Loaded with LoadLibraryA, so CMake can't see them: build them with the exe.
# engine.scripting is NOT here — the runtime loads game.dll itself (Decision G).
# engine.cooker is: the post-build step below runs it.
add_dependencies(game.runtime
        engine.platform
        engine.input
        engine.renderer
        engine.scene
        engine.physics
        engine.audio
        engine.debugdraw
        game
        engine.cooker
)

# ── Content next to the exe, so it runs straight from bin/ ────────────────
# The runtime reads everything relative to its own folder (or --project):
#   project.noxproject   project settings
#   scenes/              the .noxscene files (scenes aren't cooked, F6)
#   assets/              cooked <uuid>.noxmesh / .noxtex / .noxmtl
# Packaging (Step 4) produces the same layout in its own folder.
# All of it comes from NOX_GAME_DIR (cmake/game_dir.cmake).
add_custom_command(TARGET game.runtime POST_BUILD
        COMMAND $<TARGET_FILE:engine.cooker> --all "${NOX_GAME_DIR}/assets"
        "$<TARGET_FILE_DIR:game.runtime>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${NOX_GAME_DIR}/assets/scenes"
        "$<TARGET_FILE_DIR:game.runtime>/scenes"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${NOX_GAME_DIR}/project.noxproject"
        "$<TARGET_FILE_DIR:game.runtime>/project.noxproject"
        COMMENT "Runtime content: cooking the assets, copying scenes and project settings"
)

# ── game.package (Phase 22, Step 4) ───────────────────────────────────────
# A folder that runs on another PC: build/<preset>/package/game/
#   cmake --build --preset debug --target game.package   (or: nox package)
# Then copy that folder anywhere and run nox_game.exe in it. See
# tools/cooker/src/package.hpp for what goes in and what doesn't.
add_custom_target(game.package
        COMMAND $<TARGET_FILE:engine.cooker> --package "${NOX_GAME_DIR}" "${CMAKE_BINARY_DIR}/package/game"
        DEPENDS game.runtime engine.cooker
        COMMENT "Packaging the game into ${CMAKE_BINARY_DIR}/package/game"
        VERBATIM
)