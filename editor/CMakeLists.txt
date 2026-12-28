# editor/

add_executable(editor)

# Every source under src/, by folder (see the root CMakeLists.txt: headers are
# included by name, every folder is on the include path):
#   app/        main, EditorUI, theme, icons, crash handler, console capture, notifications
#   assets/     asset database, watcher, reloader, Content Browser model, materials
#   scene/      scene document, scene edits, Play mode, picking, gizmo, outline, camera,
#               billboards and their icon atlas, light and camera gizmo shapes
#   commands/   undo stack and the editor's commands
#   settings/   user settings, editor state, press-to-bind
#   plugins/    loading plugin DLLs, the play controls they get
#   widgets/    reflected field widgets, entity drag and drop
#   panels/     common/ viewports/ scene/ assets/ settings/ tools/
# CONFIGURE_DEPENDS: a new file is picked up on the next build, no CMake edit.
file(GLOB_RECURSE NOX_EDITOR_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp")
target_sources(editor PRIVATE ${NOX_EDITOR_SOURCES})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" FILES ${NOX_EDITOR_SOURCES})

# stb_truetype.h (vcpkg's stb) for the billboard icon atlas (scene/billboard_icons.cpp).
# Same lookup as engine/renderer; a cached result, so it costs nothing twice.
find_path(STB_INCLUDE_DIRS "stb_image.h")

nox_header_dirs(NOX_EDITOR_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(editor PRIVATE
        ${NOX_EDITOR_INCLUDE_DIRS}
        ${STB_INCLUDE_DIRS}
)

# engine.cooker.objects brings cooker.cpp, obj_parser.cpp, asset_meta.cpp,
# asset_scanner.cpp and the stb_image implementation, plus their include directories.
# engine.systems.objects brings the scene serializer, SceneAssets, RenderSystem
# and PhysicsSync — the editor owns the scene (Phase 14).
target_link_libraries(editor PRIVATE
        engine.interfaces
        engine.core.objects
        engine.systems.objects
        engine.cooker.objects
        imgui::imgui
        imguizmo::imguizmo  # translate / rotate / scale gizmos in the Scene view
        d3d12
        dxgi
        d3dcompiler
        DbgHelp
        Shell32     # ShellExecuteA — "Reveal Source in Explorer" in the Assets panel
        Comdlg32    # GetOpenFileNameA / GetSaveFileNameA — File > Open / Save As
        Ole32       # CoCreateInstance(IFileOperation) — Content Browser delete to the Recycle Bin
)

# ── Runtime-loaded modules ────────────────────────────────────────────────
# The editor loads these with LoadLibraryA instead of linking them, so CMake
# can't see the dependency. Listing them here makes building (or running) the
# editor also build every DLL it loads, so a stale or missing DLL can't cause
# a LoadLibraryA failure (error 126) at startup.
add_dependencies(editor
        engine.platform
        engine.input
        engine.renderer
        engine.scene
        engine.physics
        engine.audio
        engine.scripting
        engine.debugdraw
        game
)

# Keep the console window for debug output (LogCapture tees it into the Console panel)
target_link_options(editor PRIVATE /SUBSYSTEM:CONSOLE)

# Cooked assets go to bin/assets — the folder the runtime loads from.
# Source assets are NOT copied: the editor's asset watcher reads them in place
# from NOX_ASSET_SOURCE_DIR, and the runtime only ever reads cooked files.
add_custom_command(TARGET editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:editor>/assets"
)

# Editor resources (icon font and its licence) go next to the editor exe, in
# bin/resources. They are editor content, not game content: no UUIDs, not seen
# by the asset watcher, never packaged with nox_game.exe. The editor finds them
# relative to its exe (editor_theme.cpp, billboard_icons.cpp), not the working directory.
add_custom_command(TARGET editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "$<TARGET_FILE_DIR:editor>/resources"
)

# Where the project is when nothing else says so (EditorPaths, rule 3): the
# game this build is for (NOX_GAME_DIR). The editor's .nox/ state goes in that
# game's folder, except for the sample: there it stays in the repository root.
# A packaged editor finds its project next to editor.exe instead, and
# --project <dir> overrides both. Only these two paths are compiled in; the
# rest (assets, scenes, project file) are derived at startup.
if(NOX_GAME_IS_SAMPLE)
    set(NOX_STATE_ROOT "${CMAKE_SOURCE_DIR}")
else()
    set(NOX_STATE_ROOT "${NOX_GAME_DIR}")
endif()
target_compile_definitions(editor PRIVATE
        NOX_DEFAULT_PROJECT_DIR="${NOX_GAME_DIR}"
        NOX_DEFAULT_STATE_ROOT="${NOX_STATE_ROOT}"
        NOX_ASSET_OUTPUT_DIR="assets"
)

# ── engine.package ─────────────────────────────────────────────────────────
# The editor, the runtime, the cooker, every DLL and the sample project in
# build/<preset>/package/engine, runnable without the repository:
#   cmake --build --preset release --target engine.package   (or: nox package -Engine)
# See tools/cooker/src/package.hpp (PackageEngine).
#
# Only for the sample: it copies game.dll and the project's sources, so with
# another game it would put that game in a release of the engine.
if(NOX_GAME_IS_SAMPLE)
    add_custom_target(engine.package
            COMMAND $<TARGET_FILE:engine.cooker> --package-engine "${NOX_GAME_DIR}"
            "${CMAKE_BINARY_DIR}/package/engine"
            DEPENDS editor game.runtime engine.cooker
            COMMENT "Packaging the engine into ${CMAKE_BINARY_DIR}/package/engine"
            VERBATIM
    )
endif()