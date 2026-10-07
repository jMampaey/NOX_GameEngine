#pragma once

#include "i_game_module.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "physics_sync.hpp"
#include "texture_registry.hpp"

#include <functional>
#include <string>

// ── PlayController ─────────────────────────────────────────────────────────
//
// The editor's Edit / Play / Paused state machine (Phase 14, Step 5).
//
//   Play   — the scene is saved to an in-memory snapshot (SceneSerializer),
//            then PhysicsSync creates the bodies. From now on, every frame
//            steps physics and runs game.dll's Update.
//   Pause  — physics and the game stop; StepOnce advances exactly one frame.
//   Stop   — the bodies are destroyed and the snapshot is loaded back, so
//            nothing that happened while playing survives (Decision 8). Entity
//            IDs change on the reload, so the editor clears its selection
//            (onSceneRestored).
//
// Edit mode runs neither physics nor the game; the scene is drawn in every
// mode (RenderSystem, by the caller). Inspector transform edits while playing
// go through OnTransformEdited, which teleports the entity's body.
//
// Main thread only.

class PlayController {
public:
    enum class Mode { Edit, Play, Paused };

    // Fixed frame length for StepOnce while paused
    static constexpr float kStepDeltaTime = 1.f / 60.f;

    void Init(IScene* scene, IPhysics* physics, MaterialRegistry* materials, MeshRegistry* meshes,
              TextureRegistry* textures);

    // Project physics settings (Phase 21, Step 5). Gravity is applied when
    // Play starts and right away while playing. stepRate > 0: physics runs in
    // fixed steps of 1/stepRate s, as many per frame as the frame time needs
    // (at most kMaxStepsPerFrame); 0 (the default before this is called):
    // one step of the frame's length, as before.
    void SetPhysicsSettings(const vec3& gravity, uint32_t stepRate);
    static constexpr uint32_t kMaxStepsPerFrame = 8;

    // Called after Stop has restored the scene (entity IDs changed)
    std::function<void()> onSceneRestored;

    // Edit → Play. Returns false (and stays in Edit) if the snapshot fails.
    bool Play();
    void Pause();    // Play → Paused
    void Resume();   // Paused → Play
    void StepOnce(); // Paused: advance exactly one frame on the next Update
    void Stop();     // Play / Paused → Edit, restoring the snapshot

    // Once per frame. Play: physics step + game->Update(dt). Paused: only a
    // requested single step. Edit: nothing. game may be null (no game loaded).
    void Update(float deltaTime, IGameModule* game);

    // The inspector moved an entity. While playing (or paused) its body is
    // teleported there; in Edit mode there are no bodies and this is a no-op.
    void OnTransformEdited(EntityID entity);

    [[nodiscard]] Mode Current() const { return m_mode; }
    [[nodiscard]] bool IsEditing() const { return m_mode == Mode::Edit; }
    [[nodiscard]] uint32_t BodyCount() const { return m_physicsSync.BodyCount(); }

private:
    IScene*           m_scene     = nullptr;
    IPhysics*         m_physics   = nullptr;
    MaterialRegistry* m_materials = nullptr;
    MeshRegistry*     m_meshes    = nullptr;
    TextureRegistry*  m_textures  = nullptr;

    Mode        m_mode = Mode::Edit;
    std::string m_snapshot;
    PhysicsSync m_physicsSync;
    bool        m_stepRequested = false;

    bool     m_hasGravity  = false;
    vec3     m_gravity     = {};
    uint32_t m_stepRate    = 0;
    float    m_accumulator = 0.f; // frame time not yet simulated (fixed steps)
};
