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
        src/asset_meta.cpp
        src/asset_scanner.cpp
        src/asset_scanner.hpp
        src/cooker.cpp
        src/cooker.hpp
        src/mesh_tangents.cpp # PBR step 2: MikkTSpace tangents for .noxmesh v4
        src/mesh_tangents.hpp
        src/obj_parser.cpp
        src/obj_parser.hpp
        src/package.cpp      # Phase 22: --package, a runnable game folder
        src/package.hpp
        src/stb_impl.cpp
        src/texture_mips.cpp # PBR step 1: mip chains for .noxtex v4
        src/texture_mips.hpp
)

find_path(STB_INCLUDE_DIRS "stb_image.h")
find_package(mikktspace CONFIG REQUIRED)

target_include_directories(engine.cooker.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        ${STB_INCLUDE_DIRS}
)

# asset_meta.hpp (in shared/include) declares the .meta API; its implementation
# needs AssetID::FromString/ToString from engine.core.objects, which every
# consumer of this library already links.
target_link_libraries(engine.cooker.objects PUBLIC
        engine.interfaces
)

# nlohmann-json is PRIVATE: only the .cpp files that parse JSON (asset_meta, package, ...) include it, and it must never
# appear in a shared header (DLL rule 2 — no exceptions or STL-heavy types
# across module boundaries)
target_link_libraries(engine.cooker.objects PRIVATE
        nlohmann_json::nlohmann_json
)

# MikkTSpace (tangents) is PUBLIC: an OBJECT library doesn't carry its link
# dependencies into the consumers' link step otherwise, and the editor, CLI
# and tests all link mesh_tangents.cpp. Only mesh_tangents.cpp includes it.
target_link_libraries(engine.cooker.objects PUBLIC
        mikktspace::mikktspace
)

# ── engine.cooker (CLI) ───────────────────────────────────────────────────
add_executable(engine.cooker)

target_sources(engine.cooker PRIVATE
        src/main.cpp
)

target_link_libraries(engine.cooker PRIVATE
        engine.cooker.objects
        engine.core.objects
)