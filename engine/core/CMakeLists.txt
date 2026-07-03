add_library(engine.core.objects OBJECT)

target_sources(engine.core.objects PRIVATE
        src/memory/linear_allocator.cpp
        src/memory/pool_allocator.cpp
        src/ecs/registry.cpp
        src/events/event_bus.cpp
)

target_include_directories(engine.core.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.core.objects
        PUBLIC engine.interfaces
        PUBLIC EnTT::EnTT
)

# ── The actual DLL ─────────────────────────────────────────────────────────
add_library(engine.core SHARED)

target_sources(engine.core PRIVATE
        src/core_module.cpp
)

target_link_libraries(engine.core
        PUBLIC engine.core.objects
)

target_compile_definitions(engine.core PRIVATE
        ENGINE_CORE_EXPORTS
)