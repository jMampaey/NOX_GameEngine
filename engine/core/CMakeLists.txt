add_library(engine.core SHARED
        src/core_module.cpp
        src/memory/linear_allocator.cpp
        src/memory/linear_allocator.hpp
        src/memory/pool_allocator.cpp
        src/memory/pool_allocator.hpp
        src/ecs/registry.cpp
        src/ecs/registry.hpp
        src/events/event_bus.cpp
        src/events/event_bus.hpp)

target_sources(engine.core PRIVATE
    src/core_stub.cpp
)

target_link_libraries(engine.core
    PUBLIC engine.interfaces
    PUBLIC EnTT::EnTT
)