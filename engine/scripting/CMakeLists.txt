# engine/scripting

add_library(engine.scripting SHARED)

target_sources(engine.scripting PRIVATE
        src/scripting_module.cpp
        src/scripting_module.hpp
)

target_link_libraries(engine.scripting
    PUBLIC engine.interfaces
)