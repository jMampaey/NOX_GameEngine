add_executable(sandbox)

target_sources(sandbox PRIVATE
        src/main.cpp
)

target_link_libraries(sandbox PRIVATE
        engine.interfaces
)

# Keep the console window open so printf output is visible
target_link_options(sandbox PRIVATE
        /SUBSYSTEM:CONSOLE
)