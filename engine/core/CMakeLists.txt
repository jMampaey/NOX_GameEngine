# engine/core/

# ── engine.core.objects ───────────────────────────────────────────────────
# Building blocks linked into everything, game.dll included: allocators, ECS,
# events, asset IDs, file helpers, and the runtime resource registries.
add_library(engine.core.objects OBJECT)

target_sources(engine.core.objects PRIVATE
        src/animation/animation_playback.cpp # Skeletal animation, step 2: playback, crossfades, notifies, AnimationPoses
        src/animation/animation_pose.cpp   # Skeletal animation, step 2: sampling and pose matrices
        src/assets/asset_id.cpp
        src/io/file_utils.cpp
        src/memory/linear_allocator.cpp
        src/memory/pool_allocator.cpp
        src/ecs/registry.cpp
        src/ecs/component_registry.cpp
        src/events/event_bus.cpp
        src/resources/animation_loader.cpp # Skeletal animation, step 1: .noxskel / .noxanim
        src/resources/material_registry.cpp
        src/resources/mesh_loader.cpp
        src/resources/mesh_registry.cpp
        src/resources/texture_loader.cpp
        src/resources/texture_registry.cpp
)

target_include_directories(engine.core.objects PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(engine.core.objects
        PUBLIC engine.interfaces
        PUBLIC EnTT::EnTT
)

# ── engine.systems.objects ────────────────────────────────────────────────
# Code that drives a whole scene: the serializer, scene asset loading, the
# render system, physics sync, play sessions, project settings and the engine
# host. Linked by the editor, the tests and game.exe (Phase 22) — never by game.dll. An OBJECT library puts all its object
# files into every target that links it, so keeping these out of
# engine.core.objects is what keeps them (and nlohmann-json) out of game.dll
# (Phase 14, Revision 3). Consumers also link engine.core.objects, which
# provides MaterialRegistry, WriteFileAtomic and friends.
add_library(engine.systems.objects OBJECT)

target_sources(engine.systems.objects PRIVATE
        src/systems/scene_serializer.cpp
        src/systems/reflected_json.cpp
        src/systems/settings.cpp
        src/systems/scene_assets.cpp
        src/systems/render_system.cpp
        src/systems/physics_sync.cpp
        src/systems/play_session.cpp       # Phase 22: simulating a scene, shared by the editor and game.exe
        src/systems/stats_overlay.cpp      # nox_game.exe's stats overlay: averaging and text, no GPU
        src/systems/animation_system.cpp
        src/systems/skeleton_debug.cpp
        src/systems/camera_rig.cpp         # Phase 29: nox.ThirdPersonCamera, driven by PlaySession
        src/systems/project_settings.cpp   # Phase 22: moved from editor/src
        src/systems/engine_host.cpp        # Phase 22: module lifetime, shared by every host
        src/systems/input_bindings.cpp     # Phase 28: the project's input bindings as text
        src/systems/log_capture.cpp        # stdout/stderr for the Console panel and the log file; moved from editor/src
)

target_link_libraries(engine.systems.objects
        PUBLIC  engine.interfaces
        PRIVATE nlohmann_json::nlohmann_json   # only scene_serializer.cpp includes it
)