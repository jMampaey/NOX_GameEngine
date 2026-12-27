# tests/
#
# Test sources are grouped by what they test:
#   core/       engine.core building blocks — allocators, ECS registry, events, math, logging, reflection
#   modules/    the DLL modules through their interfaces — platform, renderer, scene, scripting, physics, audio
#   resources/  runtime asset loading — loaders and the mesh / texture / material registries
#   assets/     the asset pipeline — OBJ import, cooking, .meta files, AssetID, scanner, watcher
#   systems/    code that drives a whole scene — serializer, render system, physics sync (Phase 14)
#   soak/       long-running and concurrency tests (engine.soak target, run separately)
#   plugins/    the DLLs that test_editor_plugins.cpp and test_game_plugins.cpp load
#   support/    shared test helpers (RecordingRenderer, cooked-file writers) — headers only
#
# main.cpp (the doctest entry point) stays here and is shared by every target.
# A new test file goes into the folder that matches it; it is picked up
# automatically (file(GLOB ... CONFIGURE_DEPENDS)), no CMake edit needed.

# The editor's folders, for the editor sources and headers the tests use
nox_header_dirs(NOX_EDITOR_TEST_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/editor/src")

add_executable(engine.tests)

# Every test file in the test folders, picked up automatically like the
# editor's sources: a new test_*.cpp in one of these folders needs no CMake
# edit. CONFIGURE_DEPENDS: CMake re-globs on the next build. soak/ is not in
# this list — those tests belong to engine.soak below.
file(GLOB_RECURSE NOX_UNIT_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/modules/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/systems/*.cpp")
file(GLOB NOX_TEST_SUPPORT_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/support/*.hpp")

target_sources(engine.tests PRIVATE
        main.cpp
        ${NOX_UNIT_TEST_SOURCES}
        ${NOX_TEST_SUPPORT_HEADERS}     # shared helpers (headers — listed so they show up in the IDE)

        # Code under test that lives outside tests/ stays listed by hand: only
        # the pure-logic files. Most editor files need ImGui, ImGuizmo or D3D12,
        # which the tests don't link, so editor/src can't be globbed. Add a line
        # here when a new editor or module file gets tests.

        # editor sources under test
        "${CMAKE_SOURCE_DIR}/editor/src/app/log_capture.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/app/editor_icons.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/billboard_icons.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/billboards.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/gizmo_shapes.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/light_gizmos.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/camera_gizmos.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/collider_shapes.cpp" # Demo scene step 0: colliders in Edit mode
        "${CMAKE_SOURCE_DIR}/editor/src/scene/selection.cpp"   # Multi-select
        "${CMAKE_SOURCE_DIR}/editor/src/scene/group_transform.cpp" # Multi-select: the group gizmo's maths

        # engine sources under test (pure CPU code from a module)
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/debug_text.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/upload_ring.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/light_culling.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/frustum.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/cascade_math.cpp"  # Shadows: cascade splits, fit, caster volumes
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_database.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_watcher.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/recycle_bin.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_reloader.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/play_controller.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/scene_document.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/scene_edit.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/picking.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/selection_outline.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/component_edit.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/content_browser_model.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_drag_drop.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/material_editor.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/material_migration.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/undo_stack.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/editor_commands.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/settings/user_settings.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/settings/editor_state.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/editor_camera.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/settings/binding_capture.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/app/editor_paths.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/plugins/editor_plugins.cpp"

        # game sources under test (pure game logic, no game module): their
        # components (game.Attack, game.Health) are in this executable's
        # component list too
        "${CMAKE_SOURCE_DIR}/game/src/attack_logic.cpp"
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"          # shared helpers: #include "support/stub_renderer.hpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src" # debug_text, upload_ring, gpu_constants, color_math, light_culling, frustum, mesh_culling, billboard_layout, cascade_math
        ${STB_INCLUDE_DIRS}                    # stb_truetype.h for debug_text.cpp and billboard_icons.cpp (found in engine/renderer)
        ${NOX_EDITOR_TEST_INCLUDE_DIRS}        # every editor folder (root CMakeLists.txt, nox_header_dirs)
        "${CMAKE_SOURCE_DIR}/runtime/src"         # game_plugins.hpp, stats_overlay_switch.hpp (header-only)
        "${CMAKE_SOURCE_DIR}/game/src"            # attack_logic.hpp
        "${CMAKE_SOURCE_DIR}/game/src/components" # attack.hpp, health.hpp (included by name, as in game.dll)
)

# The billboard icon atlas tests bake the real icon font, read in place from the source tree
target_compile_definitions(engine.tests PRIVATE
        NOX_EDITOR_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/editor/resources"
)

# engine.cooker.objects provides obj_parser/cooker and their include directory;
# engine.systems.objects the scene serializer
target_link_libraries(engine.tests PRIVATE
        engine.core.objects
        engine.scene.objects
        engine.cooker.objects
        engine.systems.objects
        doctest::doctest
        psapi
        Ole32       # recycle_bin.cpp (the watcher links it; the tests replace it with a permanent delete)
        Shell32
)

# The module tests load these DLLs at runtime (LoadLibraryA), so nothing
# links them: build them with the tests. A stale DLL built against an older
# interface header has a different vtable layout - calls land in the wrong
# function (garbage handles, crashes) instead of failing to compile.
add_dependencies(engine.tests
        engine.platform
        engine.input
        engine.renderer
        engine.scene
        engine.scripting
        engine.physics
        engine.audio
        engine.debugdraw
        game
)

# Plugins to load in the tests. They go to bin/test_plugins, not bin itself:
# the engine package copies every DLL it finds directly in bin.
function(nox_test_plugin name source)
    add_library(tests.plugin_${name} SHARED "${source}")
    target_link_libraries(tests.plugin_${name} PRIVATE engine.interfaces)
    set_target_properties(tests.plugin_${name} PROPERTIES
            OUTPUT_NAME "${name}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/test_plugins"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/test_plugins"
    )
    add_dependencies(engine.tests tests.plugin_${name})
endfunction()

# Editor plugins: the same source built once per case
foreach(case IN ITEMS good refuses wrong_version no_version no_factory)
    string(TOUPPER "${case}" case_upper)
    nox_test_plugin(${case} plugins/test_plugin.cpp)
    target_compile_definitions(tests.plugin_${case} PRIVATE TEST_PLUGIN_${case_upper})
endforeach()

# A plugin for nox_game.exe
nox_test_plugin(game_good plugins/test_game_plugin.cpp)

# ── Soak tests (run separately — too slow for the test panel) ─────────────
add_executable(engine.soak)

# Every soak test, picked up automatically like the unit tests
file(GLOB NOX_SOAK_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/soak/*.cpp")

target_sources(engine.soak PRIVATE
        main.cpp
        ${NOX_SOAK_TEST_SOURCES}

        # code under test from outside tests/ (listed by hand, see engine.tests)
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_database.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/asset_watcher.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/recycle_bin.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/play_controller.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/scene_edit.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/component_edit.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/undo_stack.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/commands/editor_commands.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/assets/material_editor.cpp"  # EditorCommands' material commands call it
        "${CMAKE_SOURCE_DIR}/editor/src/settings/user_settings.cpp"    # the settings soak registers the editor's settings
        "${CMAKE_SOURCE_DIR}/editor/src/settings/editor_state.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/editor_camera.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/selection_outline.cpp"
)

# The EngineHost soak boots every module and loads game.dll at runtime
# (LoadLibraryA): build them along with the soak so they are never stale
add_dependencies(engine.soak
        engine.platform
        engine.input
        engine.renderer
        engine.scene
        engine.physics
        engine.audio
        game
)

target_include_directories(engine.soak PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        ${NOX_EDITOR_TEST_INCLUDE_DIRS}        # every editor folder (root CMakeLists.txt, nox_header_dirs)
)

# engine.cooker.objects: the asset soak drives the real scanner, watcher and cooker;
# engine.systems.objects: the scene soak drives the serializer and PhysicsSync
target_link_libraries(engine.soak PRIVATE
        engine.core.objects
        engine.scene.objects
        engine.cooker.objects
        engine.systems.objects
        doctest::doctest
        psapi
        Ole32       # recycle_bin.cpp (the watcher links it; the tests replace it with a permanent delete)
        Shell32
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
        core/test_linear_allocator.cpp
        core/test_pool_allocator.cpp
)

target_include_directories(engine.asan PRIVATE
        "${CMAKE_SOURCE_DIR}/engine/core/src"
)

target_link_libraries(engine.asan PRIVATE
        engine.core.objects.asan
        doctest::doctest
)

target_compile_options(engine.asan PRIVATE /fsanitize=address /Zi)

# Register with CTest. The soak tests get an "engine.soak: " prefix, so CI's
# push job can leave them to the nightly run (ctest --exclude-regex engine\.soak):
# without it their names are just the test case names and nothing matches.
include(doctest)
doctest_discover_tests(engine.tests)
doctest_discover_tests(engine.soak TEST_PREFIX "engine.soak: ")