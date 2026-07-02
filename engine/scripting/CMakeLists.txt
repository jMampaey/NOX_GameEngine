add_library(engine.scripting SHARED)

target_sources(engine.scripting PRIVATE
    src/scripting_stub.cpp
)

target_link_libraries(engine.scripting
    PUBLIC engine.interfaces
)