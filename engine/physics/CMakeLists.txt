include(FetchContent)

FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        GIT_TAG        v5.1.0
        SOURCE_SUBDIR  "Build"
)

set(TARGET_UNIT_TESTS        OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD       OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST  OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES           OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER            OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_DEFAULT_CMP0177 NEW)

FetchContent_MakeAvailable(JoltPhysics)

FetchContent_GetProperties(JoltPhysics SOURCE_DIR JOLT_SOURCE_DIR)

add_library(engine.physics SHARED)

target_sources(engine.physics PRIVATE
        src/physics_module.cpp
        src/physics_module.hpp
        src/jolt_config.hpp
)

target_include_directories(engine.physics PRIVATE
        "${JOLT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.physics
        PUBLIC  engine.interfaces
        PRIVATE Jolt
)

target_compile_definitions(engine.physics PRIVATE
        ENGINE_PHYSICS_EXPORTS
)

target_compile_features(engine.physics PRIVATE cxx_std_20)