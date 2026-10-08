# engine/physics/

find_package(Jolt CONFIG REQUIRED)

add_library(engine.physics SHARED)

target_sources(engine.physics PRIVATE
        src/physics_module.cpp
        src/physics_module.hpp
        src/jolt_config.hpp
)

target_include_directories(engine.physics PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.physics
        PUBLIC  engine.interfaces
        PRIVATE Jolt::Jolt
)

target_compile_definitions(engine.physics PRIVATE
        ENGINE_PHYSICS_EXPORTS
)

target_compile_features(engine.physics PRIVATE cxx_std_20)