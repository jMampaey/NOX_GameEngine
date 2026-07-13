add_library(game SHARED)

target_sources(game PRIVATE
        src/game_module.cpp
        "${CMAKE_SOURCE_DIR}/engine/core/src/events/event_bus.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/mesh_loader.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/mesh_registry.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/texture_loader.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/resources/texture_registry.cpp"
)

target_include_directories(game PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
)

target_link_libraries(game
        PUBLIC engine.interfaces
)

target_compile_definitions(game PRIVATE
        GAME_EXPORTS
)