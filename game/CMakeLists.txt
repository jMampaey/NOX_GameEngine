# game/

add_library(game SHARED)

target_sources(game PRIVATE
        src/game_module.cpp
        src/components/health.hpp
)

target_include_directories(game PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(game
        PUBLIC  engine.interfaces
        PRIVATE engine.core.objects
)

target_compile_definitions(game PRIVATE
        GAME_EXPORTS
)