# engine/debugdraw/

add_library(engine.debugdraw SHARED)

target_sources(engine.debugdraw PRIVATE
        src/debug_draw_module.cpp
)

target_include_directories(engine.debugdraw PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.debugdraw PRIVATE
        engine.interfaces
)