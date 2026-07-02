add_library(engine.renderer SHARED)

target_sources(engine.renderer PRIVATE
    src/renderer_stub.cpp
)

target_link_libraries(engine.renderer
    PUBLIC engine.interfaces
)