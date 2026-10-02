# engine/scene/

add_library(engine.scene.objects OBJECT
        src/scene_manager.cpp
        src/scene_manager.hpp
        src/engine_components.cpp
)

target_include_directories(engine.scene.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.scene.objects
        PUBLIC engine.interfaces
        PUBLIC engine.core.objects
)

add_library(engine.scene SHARED)

target_link_libraries(engine.scene
        PUBLIC engine.scene.objects
        PUBLIC engine.core.objects
)

target_compile_definitions(engine.scene PRIVATE ENGINE_SCENE_EXPORTS)