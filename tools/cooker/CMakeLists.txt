add_executable(engine.cooker)

target_sources(engine.cooker PRIVATE
        src/main.cpp
        src/obj_parser.cpp
)

target_include_directories(engine.cooker PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.cooker PRIVATE
        engine.interfaces
)