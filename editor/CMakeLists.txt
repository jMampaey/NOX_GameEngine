# editor/

add_executable(editor)

target_sources(editor PRIVATE
        src/main.cpp
        src/editor_ui.cpp
        src/editor_camera.cpp
        src/asset_watcher.cpp
        src/crash_handler.cpp
        src/crash_handler.hpp
        src/log_capture.cpp
        src/log_capture.hpp
        src/stb_impl.cpp
        src/panels/i_panel.hpp
        src/panels/panel_utils.hpp
        src/panels/scene_tree_panel.cpp
        src/panels/inspector_panel.cpp
        src/panels/materials_panel.cpp
        src/panels/materials_panel.hpp
        src/panels/viewport_panel.cpp
        src/panels/performance_panel.cpp
        src/panels/assets_panel.cpp
        src/panels/console_panel.cpp
        src/panels/console_panel.hpp
        "${CMAKE_SOURCE_DIR}/tools/cooker/src/obj_parser.cpp"
        "${CMAKE_SOURCE_DIR}/tools/cooker/src/cooker.cpp"
)

find_path(STB_INCLUDE_DIRS "stb_image.h")

target_include_directories(editor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/panels"
        "${CMAKE_SOURCE_DIR}/tools/cooker/src"
        ${STB_INCLUDE_DIRS}
)

target_link_libraries(editor PRIVATE
        engine.interfaces
        engine.core.objects
        imgui::imgui
        d3d12
        dxgi
        d3dcompiler
        DbgHelp
)

# ── Runtime-loaded modules ────────────────────────────────────────────────
# The editor loads these with LoadLibraryA instead of linking them, so CMake
# can't see the dependency. Listing them here makes building (or running) the
# editor also build every DLL it loads, so a stale or missing DLL can't cause
# a LoadLibraryA failure (error 126) at startup.
add_dependencies(editor
        engine.platform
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

add_custom_command(TARGET editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/editor/assets"
        "$<TARGET_FILE_DIR:editor>/editor/assets"
        COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:editor>/assets"
)

target_compile_definitions(editor PRIVATE
        NOX_ASSET_SOURCE_DIR="${CMAKE_SOURCE_DIR}/editor/assets"
        NOX_ASSET_OUTPUT_DIR="assets"
)