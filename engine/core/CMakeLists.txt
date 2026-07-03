add_library(engine.core SHARED
        src/core_module.cpp
        src/memory/linear_allocator.cpp
        src/memory/linear_allocator.hpp)

target_sources(engine.core PRIVATE
    src/core_stub.cpp
)

target_link_libraries(engine.core
    PUBLIC engine.interfaces
)