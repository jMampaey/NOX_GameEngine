# editor/

add_executable(editor)

target_sources(editor PRIVATE
        src/main.cpp
        src/editor_ui.cpp
        src/editor_camera.cpp
        src/editor_theme.cpp
        src/editor_theme.hpp
        src/notifications.cpp
        src/notifications.hpp
        src/mouse_capture.cpp
        src/mouse_capture.hpp
        src/picking.cpp
        src/picking.hpp
        src/scene_gizmo.cpp
        src/scene_gizmo.hpp
        src/selection_outline.cpp
        src/selection_outline.hpp
        src/debug_showcase.cpp
        src/debug_showcase.hpp
        src/asset_database.cpp
        src/asset_database.hpp
        src/asset_reloader.cpp
        src/asset_reloader.hpp
        src/asset_watcher.cpp
        src/recycle_bin.cpp
        src/recycle_bin.hpp
        src/content_browser_model.cpp
        src/content_browser_model.hpp
        src/asset_drag_drop.cpp
        src/material_editor.cpp
        src/material_editor.hpp
        src/material_migration.cpp
        src/material_migration.hpp
        src/asset_drag_drop.hpp
        src/crash_handler.cpp
        src/crash_handler.hpp
        src/log_capture.cpp
        src/log_capture.hpp
        src/play_controller.cpp
        src/play_controller.hpp
        src/scene_document.cpp
        src/scene_document.hpp
        src/scene_edit.cpp
        src/scene_edit.hpp
        src/undo_stack.cpp
        src/undo_stack.hpp
        src/editor_commands.cpp
        src/editor_commands.hpp
        src/user_settings.cpp
        src/user_settings.hpp
        src/editor_state.cpp
        src/editor_state.hpp
        src/reflected_field_ui.cpp
        src/reflected_field_ui.hpp
        src/panels/settings_window.cpp
        src/panels/settings_window.hpp
        src/panels/input_bindings_editor.cpp    # Phase 28: Project Settings > Project/Input
        src/panels/input_bindings_editor.hpp
        src/binding_capture.cpp                 # Phase 28: press to bind
        src/binding_capture.hpp
        src/component_edit.cpp
        src/component_edit.hpp
        src/component_extensions.cpp
        src/component_extensions.hpp
        src/panels/editor_panel.hpp
        src/panels/panel_utils.hpp
        src/panels/scene_tree_panel.cpp
        src/panels/inspector_panel.cpp
        src/panels/materials_panel.cpp
        src/panels/materials_panel.hpp
        src/panels/scene_view_panel.cpp
        src/panels/game_view_panel.cpp
        src/panels/game_view_panel.hpp
        src/panels/play_toolbar.hpp
        src/panels/performance_panel.cpp
        src/panels/assets_panel.cpp
        src/panels/content_browser_panel.cpp
        src/panels/content_browser_panel.hpp
        src/panels/console_panel.cpp
        src/panels/console_panel.hpp
)

target_include_directories(editor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/panels"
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

# Source assets belong to the game, not the editor: game/assets holds the
# .obj / .png sources, their committed .meta files, and the scenes.
target_compile_definitions(editor PRIVATE
        NOX_PROJECT_ROOT="${CMAKE_SOURCE_DIR}"                 # .nox/ editor state (Phase 21)
        NOX_ASSET_SOURCE_DIR="${CMAKE_SOURCE_DIR}/game/assets"
        NOX_ASSET_OUTPUT_DIR="assets"
        NOX_SCENE_DIR="${CMAKE_SOURCE_DIR}/game/assets/scenes"
        NOX_PROJECT_FILE="${CMAKE_SOURCE_DIR}/game/project.noxproject"   # project settings (Phase 21)
)