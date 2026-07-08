add_executable(engine.tests
        test_physics.cpp
        test_audio.cpp)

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
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
)

target_link_libraries(engine.tests PRIVATE
        engine.core.objects
        engine.scene.objects
        doctest::doctest
)

# Register with CTest
list(APPEND CMAKE_MODULE_PATH "${doctest_SOURCE_DIR}/scripts/cmake")
include(doctest)
doctest_discover_tests(engine.tests)