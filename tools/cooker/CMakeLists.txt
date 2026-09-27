# tools/cooker/

# ── engine.cooker.objects ─────────────────────────────────────────────────
# Cooker sources compiled once and linked into every target that cooks or
# parses assets: engine.cooker (CLI), editor (AssetWatcher) and engine.tests.
# Include directories are PUBLIC, so consumers inherit them automatically.
#
# stb_impl.cpp holds the only STB_IMAGE_IMPLEMENTATION in the project — it must
# be defined in exactly one TU per binary, and every binary that needs
# stb_image gets it through this library.
add_library(engine.cooker.objects OBJECT
        src/cooker.cpp
        src/cooker.hpp
        src/obj_parser.cpp
        src/obj_parser.hpp
        src/stb_impl.cpp
)

find_path(STB_INCLUDE_DIRS "stb_image.h")

target_include_directories(engine.cooker.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        ${STB_INCLUDE_DIRS}
)

target_link_libraries(engine.cooker.objects PUBLIC
        engine.interfaces
)

# ── engine.cooker (CLI) ───────────────────────────────────────────────────
add_executable(engine.cooker)

target_sources(engine.cooker PRIVATE
        src/main.cpp
)

target_link_libraries(engine.cooker PRIVATE
        engine.cooker.objects
)