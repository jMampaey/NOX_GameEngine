# tests/
#
# Test sources are grouped by what they test:
#   core/       engine.core building blocks — allocators, ECS registry, events, math, logging, reflection
#   modules/    the DLL modules through their interfaces — platform, renderer, scene, scripting, physics, audio
#   resources/  runtime asset loading — loaders and the mesh / texture / material registries
#   assets/     the asset pipeline — OBJ import, cooking, .meta files, AssetID, scanner, watcher
#   systems/    code that drives a whole scene — serializer, render system, physics sync (Phase 14)
#   soak/       long-running and concurrency tests (engine.soak target, run separately)
#   support/    shared test helpers (RecordingRenderer, cooked-file writers) — headers only
#
# main.cpp (the doctest entry point) stays here and is shared by every target.
# A new test file goes into the folder that matches it and into the list below.

# The editor's folders, for the editor sources and headers the tests use
nox_header_dirs(NOX_EDITOR_TEST_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/editor/src")

add_executable(engine.tests)

target_sources(engine.tests PRIVATE
        main.cpp

        # core
        core/test_linear_allocator.cpp
        core/test_pool_allocator.cpp
        core/test_registry.cpp
        core/test_event_bus.cpp
        core/test_math.cpp
        core/test_log.cpp
        core/test_file_utils.cpp
        core/test_reflection.cpp
        core/test_game_context.cpp
        core/test_component_icons.cpp        # Editor icons: r.Icon() metadata on components

        # modules
        modules/test_platform_input.cpp      # Phase 28: input events, key names
        modules/test_input.cpp               # Phase 28: actions, contexts, modifiers
        modules/test_renderer.cpp
        modules/test_debug_text.cpp          # Debug labels: font atlas bake, text layout (no GPU)
        modules/test_renderer_debug_text.cpp # Debug labels: DrawDebugText / SetDebugTextScale safety, RecordingRenderer
        modules/test_debug_draw_labels.cpp   # Debug labels: DrawLabel -> DrawDebugText, depth, X-ray, ageing
        modules/test_billboards.cpp          # Editor billboards: pixel rects, instances, budget, RecordingRenderer
        modules/test_upload_ring.cpp         # Lighting: per-frame constant ring, alignment, overflow (no GPU)
        modules/test_gpu_constants.cpp       # Lighting: cbuffer layouts, frame and draw constants (no GPU)
        modules/test_color_math.cpp          # Lighting: sRGB, ACES tonemap curve, exposure (no GPU)
        modules/test_light_culling.cpp       # Lighting: point lights per view, frustum test, nearest 64 (no GPU)
        modules/test_frustum.cpp             # Frustum culling: planes, spheres, oriented boxes (no GPU)
        modules/test_mesh_culling.cpp        # Frustum culling: DrawMesh decision, counters, toggle, RecordingRenderer
        systems/test_culling_summary.cpp     # Frustum culling: the Performance panel's culling line and switch
        modules/test_scene.cpp
        modules/test_scene_components.cpp
        modules/test_scripting.cpp
        modules/test_physics.cpp
        modules/test_physics_baseline.cpp
        modules/test_audio.cpp

        # resources
        resources/test_resource_registry.cpp
        resources/test_mesh_loader.cpp
        resources/test_mesh_registry.cpp
        resources/test_texture.cpp
        resources/test_material_registry.cpp

        # assets
        assets/test_obj_handedness.cpp
        assets/test_winding.cpp
        assets/test_cooker.cpp
        assets/test_cooked_assets.cpp
        assets/test_asset_id.cpp
        assets/test_asset_meta.cpp
        assets/test_material_asset.cpp
        assets/test_asset_scanner.cpp
        assets/test_asset_watcher.cpp
        assets/test_package.cpp

        # systems
        systems/test_scene_serializer.cpp
        systems/test_scene_serializer_components.cpp
        systems/test_entity_uuid.cpp
        systems/test_render_system.cpp
        systems/test_lighting.cpp            # Lighting: light components, CollectLighting, SetLighting, scene files
        systems/test_physics_sync.cpp
        systems/test_character_sync.cpp      # Phase 29: nox.CharacterController, CharacterMotion
        systems/test_camera_rig.cpp          # Phase 29: nox.ThirdPersonCamera, CameraRig
        systems/test_asset_reloader.cpp
        systems/test_play_controller.cpp
        systems/test_scene_document.cpp
        systems/test_scene_edit.cpp
        systems/test_picking.cpp
        systems/test_selection_outline.cpp
        systems/test_selection.cpp           # Multi-select: set / toggle / range / prune / top-most
        systems/test_multi_select_overlays.cpp # Multi-select: outline and billboard tint for the whole selection
        systems/test_component_edit.cpp
        systems/test_content_browser_model.cpp
        systems/test_asset_drag_drop.cpp
        systems/test_material_migration.cpp
        systems/test_material_editor.cpp
        systems/test_undo_stack.cpp
        systems/test_editor_commands.cpp
        systems/test_structure_commands.cpp
        systems/test_settings.cpp
        systems/test_user_settings.cpp
        systems/test_editor_state.cpp
        systems/test_settings_window.cpp
        systems/test_project_settings.cpp
        systems/test_settings_persistence.cpp
        systems/test_play_controller_fixed_step.cpp
        systems/test_play_session.cpp
        systems/test_input_bindings.cpp      # Phase 28: bindings text, applying it to engine.input
        systems/test_binding_capture.cpp     # Phase 28: press to bind
        systems/test_editor_icons.cpp        # Editor icons: named icons, asset kinds, ByName, atlas codepoints
        systems/test_billboard_icons.cpp     # Editor billboards: icon atlas bake, UV rects, upload (real lucide.ttf)
        systems/test_scene_billboards.cpp    # Editor billboards: which entities, categories, positions, renderer items
        systems/test_gizmo_shapes.cpp        # Editor billboards: light and camera gizmo shapes and lines
        systems/test_billboard_settings.cpp  # Editor billboards: user settings, Show filter, no billboards outside the Scene view

        # shared helpers (headers — listed so they show up in the IDE)
        support/stub_renderer.hpp
        support/cooked_files.hpp
        support/test_file_io.hpp
        support/test_paths.hpp
        support/settings_test_utils.hpp

        # editor sources under test
        "${CMAKE_SOURCE_DIR}/editor/src/app/log_capture.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/app/editor_icons.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/billboard_icons.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/billboards.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/gizmo_shapes.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/light_gizmos.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/camera_gizmos.cpp"
        "${CMAKE_SOURCE_DIR}/editor/src/scene/selection.cpp"   # Multi-select

        # engine sources under test (pure CPU code from a module)
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/debug_text.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/upload_ring.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/light_culling.cpp"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src/frustum.cpp"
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
)

target_include_directories(engine.tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"          # shared helpers: #include "support/stub_renderer.hpp"
        "${CMAKE_SOURCE_DIR}/engine/core/src"
        "${CMAKE_SOURCE_DIR}/engine/scene/src"
        "${CMAKE_SOURCE_DIR}/engine/renderer/src" # debug_text, upload_ring, gpu_constants, color_math, light_culling, frustum, mesh_culling, billboard_layout
        ${STB_INCLUDE_DIRS}                    # stb_truetype.h for debug_text.cpp and billboard_icons.cpp (found in engine/renderer)
        ${NOX_EDITOR_TEST_INCLUDE_DIRS}        # every editor folder (root CMakeLists.txt, nox_header_dirs)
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

# ── Soak tests (run separately — too slow for the test panel) ─────────────
add_executable(engine.soak)

target_sources(engine.soak PRIVATE
        main.cpp
        soak/test_soak.cpp
        soak/test_integrated_soak.cpp
        soak/test_hotreload_race.cpp
        soak/test_asset_soak.cpp
        soak/test_scene_soak.cpp
        soak/test_undo_soak.cpp
        soak/test_settings_soak.cpp
        soak/test_engine_host_soak.cpp        # Phase 22: boot / play / shutdown, 40 rounds
        soak/test_input_soak.cpp              # Phase 28: random input, rebinding, DLL reloads
        soak/test_character_soak.cpp          # Phase 29: character + follow camera, Play / Stop rounds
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