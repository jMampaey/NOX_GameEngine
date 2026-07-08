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
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
)

target_link_libraries(engine.tests PRIVATE
        engine.core.objects
        engine.scene.objects
        doctest::doctest
        psapi
)

# ── Soak tests (run separately — too slow for the test panel) ─────────────
add_executable(engine.soak)

target_sources(engine.soak PRIVATE
        main.cpp
        test_soak.cpp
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

# Register with CTest
include(doctest)
doctest_discover_tests(engine.tests)
doctest_discover_tests(engine.soak)