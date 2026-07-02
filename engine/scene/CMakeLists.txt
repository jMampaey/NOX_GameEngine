add_library(engine.scene SHARED)

target_sources(engine.scene PRIVATE
    src/scene_stub.cpp
)

target_link_libraries(engine.scene
    PUBLIC engine.interfaces
)