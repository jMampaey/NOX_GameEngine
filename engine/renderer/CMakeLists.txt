add_library(engine.renderer SHARED
        src/d3d12_renderer.hpp)

target_sources(engine.renderer PRIVATE
        src/d3d12_renderer.cpp
)

target_include_directories(engine.renderer PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory"
)

target_link_libraries(engine.renderer
        PUBLIC engine.interfaces
        PRIVATE engine.core.objects
)

# Link against D3D12 and DXGI — these are part of the Windows SDK
target_link_libraries(engine.renderer PRIVATE
        d3d12
        dxgi
        d3dcompiler
)

target_compile_definitions(engine.renderer PRIVATE
        ENGINE_RENDERER_EXPORTS
)