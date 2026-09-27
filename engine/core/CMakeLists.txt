# engine/core/

add_library(engine.core.objects OBJECT)

target_sources(engine.core.objects PRIVATE
        src/assets/asset_id.cpp
        src/memory/linear_allocator.cpp
        src/memory/pool_allocator.cpp
        src/ecs/registry.cpp
        src/events/event_bus.cpp
        src/resources/material_registry.cpp
        src/resources/mesh_loader.cpp
        src/resources/mesh_registry.cpp
        src/resources/texture_loader.cpp
        src/resources/texture_registry.cpp
)

target_include_directories(engine.core.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.core.objects
        PUBLIC engine.interfaces
        PUBLIC EnTT::EnTT
)