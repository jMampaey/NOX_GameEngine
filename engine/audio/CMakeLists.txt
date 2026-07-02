add_library(engine.audio SHARED)

target_sources(engine.audio PRIVATE
    src/audio_stub.cpp
)

target_link_libraries(engine.audio
    PUBLIC engine.interfaces
)