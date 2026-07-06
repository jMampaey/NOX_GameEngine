add_library(engine.scene SHARED
        src/scene_manager.cpp
        src/scene_manager.hpp)

target_sources(engine.scene PRIVATE
        src/scene_manager.cpp
)

target_include_directories(engine.scene PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

# Links against engine.core.objects directly so it can use Registry internally
target_link_libraries(engine.scene
        PUBLIC  engine.interfaces
        PRIVATE engine.core.objects
)

target_compile_definitions(engine.scene PRIVATE
        ENGINE_SCENE_EXPORTS
)