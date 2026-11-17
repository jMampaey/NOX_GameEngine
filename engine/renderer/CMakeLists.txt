# engine/renderer/

add_library(engine.renderer SHARED
        src/d3d12/d3d12_renderer.hpp)

target_sources(engine.renderer PRIVATE
        # d3d12/: D3D12Renderer, one class split by feature (the list is in d3d12_renderer.hpp)
        # The files directly in src/ use no D3D12 and are tested in engine.tests
        src/d3d12/d3d12_renderer_types.hpp      # limits, heap slots, RenderView / GPUMesh / GPUTexture
        src/d3d12/d3d12_renderer_internal.hpp   # shared by the renderer's .cpp files: compile flags, mesh root slots, shader helpers
        src/d3d12/d3d12_renderer.cpp            # Init/Shutdown, device, frame loop, GPU timing, DLL exports
        src/d3d12/d3d12_renderer_views.cpp      # offscreen views: targets, BeginView/EndView, present
        src/d3d12/d3d12_renderer_resources.cpp  # mesh and texture upload/destroy, material texture binding
        src/d3d12/d3d12_renderer_mesh.cpp       # constant ring, mesh + depth prepass pipelines, DrawMesh, mesh queue
        src/d3d12/d3d12_renderer_tonemap.cpp    # tonemap pipeline, end of a view's scene phase
        src/d3d12/d3d12_renderer_outline.cpp    # selection outline: mask + edge passes
        src/d3d12/d3d12_renderer_debug_draw.cpp # DrawDebugLines, DrawDebugText, the debug font atlas
        src/d3d12/d3d12_renderer_billboards.cpp # DrawBillboards: pipeline, instance buffers, the two depth passes
        src/d3d12/d3d12_renderer_shadows.cpp    # shadow map array, shadow PSOs, cascades, the shadow pass
        src/d3d12/d3d12_shader_compile.cpp      # shader files next to the DLL: path, read, BOM-safe compile
        src/d3d12/d3d12_renderer_environment.cpp
        src/d3d12/d3d12_renderer_sky.cpp

        src/billboard_layout.hpp    # billboard instances + pixel rects (no D3D12, tested in engine.tests)
        src/debug_line_budget.hpp   # DrawDebugLines: points that fit the frame budget (tested in engine.tests)
        src/debug_text.hpp
        src/debug_text.cpp          # debug font atlas + text layout (no D3D12, tested in engine.tests)
        src/upload_ring.hpp
        src/upload_ring.cpp         # per-frame constant allocator (no D3D12, tested in engine.tests)
        src/gpu_constants.hpp       # C++ side of mesh_shader.hlsl's cbuffers (tested in engine.tests)
        src/color_math.hpp          # CPU copy of shaders/color_common.hlsl (tested in engine.tests)
        src/lighting_math.hpp       # CPU copy of shaders/lighting_common.hlsl (tested in engine.tests)
        src/gpu_timing.hpp          # per-pass GPU time arithmetic (tested in engine.tests)
        src/frustum.hpp
        src/frustum.cpp             # view frustum planes, sphere and oriented-box tests (tested in engine.tests)
        src/mesh_culling.hpp        # DrawMesh culling decision + per-frame counters (tested in engine.tests)
        src/light_culling.hpp
        src/light_culling.cpp       # point lights per view: frustum + nearest 64 (tested in engine.tests)
        src/cascade_math.hpp
        src/cascade_math.cpp        # shadow cascades: splits, stable fit, caster volumes, selection (tested in engine.tests)
        src/shadow_constants.hpp    # C++ side of mesh_shader.hlsl's Shadow cbuffer (b2) (tested in engine.tests)
        src/shadow_debug.hpp        # cascades as boxes for GetShadowCascadeBounds (tested in engine.tests)
        src/environment_constants.hpp
        src/sky_constants.hpp
)

# stb_truetype.h comes with vcpkg's stb, next to stb_image.h (the cooker finds the same folder)
find_path(STB_INCLUDE_DIRS "stb_image.h")

target_include_directories(engine.renderer PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/d3d12" # includes by file name only, like shared/include
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory"
        ${STB_INCLUDE_DIRS}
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

# Copy all shaders to bin directory alongside the renderer DLL. Includes too
# (color_common.hlsl): D3DCompileFromFile resolves #include next to the shader.
# A new .hlsl file needs a CMake reload to be picked up by the glob.
file(GLOB RENDERER_SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/*.hlsl")
foreach(SHADER ${RENDERER_SHADERS})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    configure_file(${SHADER} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${SHADER_NAME}" COPYONLY)
endforeach()

# The debug-text font and its licence, next to the renderer DLL like the
# shaders. Runtime files: the packager copies both into the game package.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/JetBrainsMono-Regular.ttf"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/JetBrainsMono-Regular.ttf" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts/LICENSE-JetBrainsMono.txt"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-JetBrainsMono.txt" COPYONLY)