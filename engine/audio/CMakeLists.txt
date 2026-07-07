include(FetchContent)

FetchContent_Declare(
        miniaudio
        GIT_REPOSITORY https://github.com/mackron/miniaudio.git
        GIT_TAG        0.11.21
)

# Miniaudio has no CMakeLists.txt — FetchContent just downloads the repo.
# We grab the header path manually after population.
FetchContent_MakeAvailable(miniaudio)
FetchContent_GetProperties(miniaudio SOURCE_DIR MINIAUDIO_SOURCE_DIR)

add_library(engine.audio SHARED
        src/audio_module.hpp)

target_sources(engine.audio PRIVATE
        src/audio_module.cpp
        src/audio_module.hpp
        src/miniaudio_config.hpp
)

target_include_directories(engine.audio PRIVATE
        "${MINIAUDIO_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.audio
        PUBLIC engine.interfaces
)

target_compile_definitions(engine.audio PRIVATE
        ENGINE_AUDIO_EXPORTS
)

# Miniaudio needs these system libs on Windows
target_link_libraries(engine.audio PRIVATE
        ole32
        winmm
)