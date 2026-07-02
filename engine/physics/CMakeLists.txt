add_library(engine.physics SHARED)

target_sources(engine.physics PRIVATE
    src/physics_stub.cpp
)

target_link_libraries(engine.physics
    PUBLIC engine.interfaces
)