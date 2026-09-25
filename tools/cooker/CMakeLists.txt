# tools/cooker/

add_executable(engine.cooker)

target_sources(engine.cooker PRIVATE
        src/main.cpp
        src/cooker.cpp
        src/obj_parser.cpp
        src/stb_impl.cpp
)

find_path(STB_INCLUDE_DIRS "stb_image.h")

target_include_directories(engine.cooker PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        ${STB_INCLUDE_DIRS}
)

target_link_libraries(engine.cooker PRIVATE
        engine.interfaces
)