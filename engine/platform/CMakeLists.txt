# engine/platform/

add_library(engine.platform SHARED)

target_sources(engine.platform PRIVATE
        src/win32_platform.cpp
)

target_include_directories(engine.platform PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.platform
        PUBLIC engine.interfaces
)

# Link against Win32 — needed for CreateWindowEx, GetAsyncKeyState, etc.
target_link_libraries(engine.platform PRIVATE
        user32
        gdi32
)

target_compile_definitions(engine.platform PRIVATE
        ENGINE_PLATFORM_EXPORTS
        UNICODE
        _UNICODE
)