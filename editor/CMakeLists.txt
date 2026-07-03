add_executable(editor
        src/editor_ui.cpp
        src/editor_ui.hpp
        src/main.cpp)

target_sources(editor PRIVATE
        src/main.cpp
        src/editor_ui.cpp
)

target_include_directories(editor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(editor PRIVATE
        engine.interfaces
        imgui
)

# Keep the console window for debug output
target_link_options(editor PRIVATE /SUBSYSTEM:CONSOLE)