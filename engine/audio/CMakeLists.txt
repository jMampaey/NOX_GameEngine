# engine/audio/

find_path(MINIAUDIO_INCLUDE_DIRS "miniaudio.h")

add_library(engine.audio SHARED)

target_sources(engine.audio PRIVATE
        src/audio_module.cpp
        src/audio_module.hpp
        src/miniaudio_config.hpp
)

target_include_directories(engine.audio PRIVATE
        "${MINIAUDIO_INCLUDE_DIRS}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.audio
        PUBLIC engine.interfaces
)

target_compile_definitions(engine.audio PRIVATE
        ENGINE_AUDIO_EXPORTS
)

target_link_libraries(engine.audio PRIVATE
        ole32
        winmm
)