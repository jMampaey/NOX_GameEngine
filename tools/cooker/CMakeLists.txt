# tools/cooker/

# ── engine.cooker.objects ─────────────────────────────────────────────────
# Cooker sources compiled once and linked into every target that cooks or
# parses assets: engine.cooker (CLI), editor (AssetWatcher) and engine.tests.
# Include directories are PUBLIC, so consumers inherit them automatically.
#
# stb_impl.cpp holds the only STB_IMAGE_IMPLEMENTATION in the project and
# cgltf_impl.cpp the only CGLTF_IMPLEMENTATION — each must be defined in
# exactly one TU per binary, and every binary that needs them gets them
# through this library.
add_library(engine.cooker.objects OBJECT
        src/anim_cook.cpp    # Skeletal animation, step 1: skeletons and clips to .noxskel / .noxanim
        src/anim_cook.hpp
        src/asset_meta.cpp
        src/asset_scanner.cpp
        src/asset_scanner.hpp
        src/cgltf_impl.cpp   # glTF import, step 1: the cgltf implementation
        src/cooker.cpp
        src/cooker.hpp
        src/environment_cook.cpp # HDR environment maps, step 1: .hdr -> .noxenv (prefiltered cube + SH9)
        src/environment_cook.hpp
        src/gltf_parser.cpp  # glTF import, step 1: .gltf / .glb -> ImportedScene
        src/gltf_parser.hpp
        src/imported_scene.hpp # glTF import, step 1: the importer-neutral model
        src/model_cook.cpp   # glTF import, step 4: a model's meshes to .noxmesh v5
        src/model_cook.hpp
        src/model_import.cpp # glTF import, step 5: materials and textures
        src/model_import.hpp
        src/model_meta.cpp   # glTF import, step 2: a model's sub-asset list in its .meta
        src/model_meta.hpp
        src/model_anim.cpp   # Skeletal animation, step 1: skeletons and clips as model sub-assets
        src/model_anim.hpp
        src/mesh_tangents.cpp # PBR step 2: MikkTSpace tangents for .noxmesh v4
        src/mesh_tangents.hpp
        src/obj_parser.cpp
        src/obj_parser.hpp
        src/package.cpp      # Phase 22: --package, a runnable game folder
        src/package.hpp
        src/stb_impl.cpp
        src/texture_mips.cpp # PBR step 1: mip chains for .noxtex v4
        src/texture_mips.hpp
        src/asset_references.cpp
        src/asset_references.hpp
)

find_path(STB_INCLUDE_DIRS "stb_image.h")
find_path(CGLTF_INCLUDE_DIRS "cgltf.h") # header-only; vcpkg's port has no CMake config
find_package(mikktspace CONFIG REQUIRED)

# cgltf's include directory is PRIVATE: only cgltf_impl.cpp and
# gltf_parser.cpp include cgltf.h; consumers see only imported_scene.hpp.
target_include_directories(engine.cooker.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        ${STB_INCLUDE_DIRS}
)
target_include_directories(engine.cooker.objects PRIVATE
        ${CGLTF_INCLUDE_DIRS}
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