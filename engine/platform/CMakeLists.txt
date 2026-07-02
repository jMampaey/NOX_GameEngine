add_library(engine.platform SHARED)

target_sources(engine.platform PRIVATE
    src/platform_stub.cpp
)

target_link_libraries(engine.platform
    PUBLIC Engine.interfaces
)