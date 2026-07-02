add_library(game SHARED)

target_sources(game PRIVATE
    src/game_stub.cpp
)

target_link_libraries(game PRIVATE
    engine.interfaces
)