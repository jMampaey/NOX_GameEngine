add_executable(editor)

target_sources(editor PRIVATE
        src/main.cpp
        src/editor_ui.cpp
        src/panels/scene_tree_panel.cpp
        src/panels/inspector_panel.cpp
        src/panels/viewport_panel.cpp
        src/panels/performance_panel.cpp
        src/editor_camera.cpp
        src/asset_watcher.cpp
        src/panels/assets_panel.cpp
        src/panels/i_panel.hpp
        src/stb_impl.cpp
        "${CMAKE_SOURCE_DIR}/tools/cooker/src/obj_parser.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/events/event_bus.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/mesh_loader.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/mesh_registry.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/texture_loader.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/texture_registry.cpp"
)

find_path(STB_INCLUDE_DIRS "stb_image.h")

target_include_directories(editor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/panels"
        "${CMAKE_SOURCE_DIR}/tools/cooker/src"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        ${STB_INCLUDE_DIRS}
)

target_link_libraries(editor PRIVATE
        engine.interfaces
        imgui::imgui
        d3d12
        dxgi
        d3dcompiler
)

# Keep the console window for debug output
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