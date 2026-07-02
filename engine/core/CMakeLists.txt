add_library(engine.core SHARED)

target_sources(engine.core PRIVATE
    src/core_stub.cpp
)

target_link_libraries(engine.core
    PUBLIC engine.interfaces
)