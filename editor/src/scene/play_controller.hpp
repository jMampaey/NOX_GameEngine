#pragma once

#include "i_game_module.hpp"
#include "i_input.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "play_session.hpp"
#include "texture_registry.hpp"
#include "animation_system.hpp"

#include <functional>
#include <string>

// ── PlayController ─────────────────────────────────────────────────────────
//
// The editor's Edit / Play / Paused state machine (Phase 14, Step 5).
// Simulating itself — bodies, fixed physics steps, the game update — is a
// PlaySession (Phase 22), shared with game.exe. What stays here is what only
// the editor needs: the modes and the snapshot.
//
//   Play   — the scene is saved to an in-memory snapshot (SceneSerializer),
//            then the PlaySession starts. From now on, every frame steps
//            physics and runs game.dll's Update.
//   Pause  — physics and the game stop; StepOnce advances exactly one step.
//   Stop   — the session ends and the snapshot is loaded back, so nothing
//            that happened while playing survives (Decision 8). Entity IDs
//            change on the reload, so the editor clears its selection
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

    // Step length for StepOnce while paused when no step rate is set
    static constexpr float    kStepDeltaTime    = PlaySession::kDefaultStepTime;
    static constexpr uint32_t kMaxStepsPerFrame = PlaySession::kMaxStepsPerFrame;

    // input (Phase 29, optional): what the follow cameras read Look from
    void Init(IScene* scene, IPhysics* physics, MaterialRegistry* materials, MeshRegistry* meshes,
              TextureRegistry* textures, const IInput* input = nullptr);

    // Project physics settings (Phase 21, Step 5) — see PlaySession
    void SetPhysicsSettings(const vec3& gravity, uint32_t stepRate);
    // Project collision settings (Physics triggers and a first attack, D4) — see PlaySession
    void SetCollisionMatrix(const CollisionMatrix& matrix) { m_session.SetCollisionMatrix(matrix); }

    // Called after Stop has restored the scene (entity IDs changed)
    std::function<void()> onSceneRestored;

    // Edit → Play. Returns false (and stays in Edit) if the snapshot fails.
    bool Play();
    void Pause();    // Play → Paused
    void Resume();   // Paused → Play
    void StepOnce(); // Paused: advance exactly one step on the next Update
    void Stop();     // Play / Paused → Edit, restoring the snapshot

    // Once per frame. Play: PlaySession::Tick. Paused: only a requested
    // single step. Edit: nothing. game may be null (no game loaded).
    void Update(float deltaTime, IGameModule* game);

    // The inspector moved an entity. While playing (or paused) its body is
    // teleported there; in Edit mode there are no bodies and this is a no-op.
    void OnTransformEdited(EntityID entity);

    [[nodiscard]] Mode Current() const { return m_mode; }
    [[nodiscard]] bool IsEditing() const { return m_mode == Mode::Edit; }
    [[nodiscard]] uint32_t BodyCount() const { return m_session.BodyCount(); }

    /// Sets the animation update PlaySession runs after the game update.
    /// @param animation Usually EngineHost::animation, or null.
    void SetAnimation(AnimationSystem* animation) { m_session.SetAnimation(animation); }

    /// Sets the bus PlaySession publishes collision events on.
    /// @param events Usually EngineHost::eventBus, or null.
    void SetEventBus(EventBus* events) { m_session.SetEventBus(events); }

    /// @return True while a PlaySession runs (Play or Paused); false in Edit mode.
    [[nodiscard]] bool IsSimulating() const { return m_session.IsActive(); }

private:
    IScene*           m_scene     = nullptr;
    IPhysics*         m_physics   = nullptr;
    MaterialRegistry* m_materials = nullptr;
    MeshRegistry*     m_meshes    = nullptr;
    TextureRegistry*  m_textures  = nullptr;

    Mode        m_mode = Mode::Edit;
    std::string m_snapshot;
    PlaySession m_session;
    bool        m_stepRequested = false;
};