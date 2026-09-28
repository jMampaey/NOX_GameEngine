# tests/

add_executable(engine.tests)

target_sources(engine.tests PRIVATE
        main.cpp
        test_linear_allocator.cpp
        test_pool_allocator.cpp
        test_registry.cpp
        test_event_bus.cpp
        test_renderer.cpp
        test_math.cpp
        test_scene.cpp
        test_scripting.cpp
        test_physics.cpp
        test_audio.cpp
        test_physics_baseline.cpp
        test_mesh_loader.cpp
        test_cooker.cpp
        test_mesh_registry.cpp
        test_winding.cpp
        test_obj_handedness.cpp
        test_resource_registry.cpp
        test_asset_id.cpp
        test_asset_meta.cpp
        test_cooked_assets.cpp
        test_asset_scanner.cpp
        test_asset_watcher.cpp
        test_texture.cpp
        test_material_registry.cpp
        test_log.cpp
        "${CMAKE_SOURCE_DIR}/editor/src/log_capture.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/asset_database.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/asset_watcher.cpp"
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        "${CMAKE_SOURCE_DIR}/editor/src"
)

# engine.cooker.objects provides obj_parser/cooker and their include directory
target_link_libraries(engine.tests PRIVATE
        engine.core.objects
        engine.scene.objects
        engine.cooker.objects
        doctest::doctest
        psapi
)

# ── Soak tests (run separately — too slow for the test panel) ─────────────
add_executable(engine.soak)

target_sources(engine.soak PRIVATE
        main.cpp
        test_soak.cpp
        test_integrated_soak.cpp
        test_hotreload_race.cpp
)

target_include_directories(engine.soak PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
)

target_link_libraries(engine.soak PRIVATE
        engine.core.objects
        engine.scene.objects
        doctest::doctest
        psapi
)

# ── ASan allocator tests ───────────────────────────────────────────────────
add_library(engine.core.objects.asan OBJECT)

target_sources(engine.core.objects.asan PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory/linear_allocator.cpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src/memory/pool_allocator.cpp"
)

target_include_directories(engine.core.objects.asan PUBLIC
        "${CMAKE_SOURCE_DIR}/engine/core/src"
)

target_link_libraries(engine.core.objects.asan PUBLIC engine.interfaces)
target_compile_options(engine.core.objects.asan PRIVATE /fsanitize=address /Zi)

add_executable(engine.asan)

target_sources(engine.asan PRIVATE
        main.cpp
        test_linear_allocator.cpp
        test_pool_allocator.cpp
)

target_include_directories(engine.asan PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
)

target_link_libraries(engine.asan PRIVATE
        engine.core.objects.asan
        doctest::doctest
)

target_compile_options(engine.asan PRIVATE /fsanitize=address /Zi)

# Register with CTest
include(doctest)
doctest_discover_tests(engine.tests)
doctest_discover_tests(engine.soak)
