# engine/input/ (Phase 28)
#
# Actions from platform input events. No Win32 and no device code here: the
# platform (keyboard, mouse) and, from Step 3, XInput feed it events, so the
# whole module is tested with hand-made events.

add_library(engine.input SHARED)

target_sources(engine.input PRIVATE
        src/input_module.cpp
        src/input_module.hpp
)

target_include_directories(engine.input PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.input
        PUBLIC engine.interfaces
)

target_compile_definitions(engine.input PRIVATE
        ENGINE_INPUT_EXPORTS
)