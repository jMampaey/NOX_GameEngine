# engine/input/ (Phase 28)
#
# Actions from platform input events (keyboard, mouse) and the gamepad.
# The only device code is xinput_gamepad.cpp; XInput is loaded at runtime, so
# nothing extra is linked and a PC without it simply has no gamepad. Tests
# drive the module with hand-made events and InjectGamepad.

add_library(engine.input SHARED)

target_sources(engine.input PRIVATE
        src/input_module.cpp
        src/input_module.hpp
        src/xinput_gamepad.cpp
        src/xinput_gamepad.hpp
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