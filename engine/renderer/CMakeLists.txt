# engine/renderer/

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

target_link_libraries(engine.renderer PRIVATE
        d3d12
        dxgi
        d3dcompiler
)

target_compile_definitions(engine.renderer PRIVATE
        ENGINE_RENDERER_EXPORTS
)

# Copy all shaders to bin directory alongside the renderer DLL
file(GLOB RENDERER_SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/*.hlsl")
foreach(SHADER ${RENDERER_SHADERS})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    configure_file(${SHADER} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SHADER_NAME}" COPYONLY)
endforeach()