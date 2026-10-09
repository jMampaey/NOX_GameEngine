#pragma once

#include "i_game_module.hpp"
#include "i_input.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "physics_sync.hpp"
#include "types.hpp"

// ── PlaySession (Phase 22, Step 2) ─────────────────────────────────────────
//
// A scene being simulated: physics bodies, fixed physics steps and the game
// update — everything "playing" means, without the editor's Edit / Play /
// Paused state machine or its snapshot. The editor's PlayController is built
// on top of it; game.exe uses it directly.
//
//   Begin(scene, physics) — applies the project gravity (if set), creates the
//                           bodies and characters (PhysicsSync) and starts the
//                           session.
//   Tick(dt, game)        — once per frame: as many fixed physics steps as the
//                           frame time needs (at most kMaxStepsPerFrame), then
//                           game->Update(dt) once with the real frame time.
//                           Characters move inside the fixed steps (Phase 29):
//                           what the game sets in Update of frame N is used by
//                           the steps of frame N+1.
//                           Then the follow cameras (CameraRig, Phase 29,
//                           Step 5), every frame, after the game update.
//   StepOnce(game)        — exactly one fixed step and one game update (the
//                           editor's Step button while paused), then the cameras.
//   End()                 — destroys the bodies and characters. The scene is
//                           left as it is; restoring it is the caller's business.
//
// stepRate > 0: physics runs in steps of 1/stepRate s whatever the frame
// rate. A tiny tolerance keeps 60 fps at 60 Hz from skipping a step to float
// rounding; after a hitch the backlog is dropped instead of running dozens of
// steps in one frame. stepRate 0: one step of the frame's length.
//
// Part of engine.systems.objects (editor, tests and game.exe — never
// game.dll). Main thread only.

class PlaySession {
public:
    // Fixed step when stepRate is 0 and a single step is requested (StepOnce)
    static constexpr float    kDefaultStepTime  = 1.f / 60.f;
    static constexpr uint32_t kMaxStepsPerFrame = 8;

    PlaySession() = default;
    ~PlaySession() { End(); }

    PlaySession(const PlaySession&)            = delete;
    PlaySession& operator=(const PlaySession&) = delete;

    // Project physics settings. Gravity is applied by Begin, and right away if
    // it changes while a session is active (bodies and characters alike).
    void SetPhysicsSettings(const vec3& gravity, uint32_t stepRate);

    // The input the follow cameras read their Look actions from (Phase 29).
    // Optional: without it (or while it is disabled) cameras only follow.
    void SetInput(const IInput* input) { m_input = input; }

    // Starts the session (ends a previous one first). Returns the number of
    // physics bodies created. Works with a null physics (nothing simulates,
    // the game still updates).
    uint32_t Begin(IScene* scene, IPhysics* physics);

    // Once per frame while active; no-op otherwise. game may be null.
    void Tick(float deltaTime, IGameModule* game);

    // One fixed step + one game update; no-op when not active
    void StepOnce(IGameModule* game);

    // An entity was moved by hand (Inspector, gizmo): teleport its body or character
    void OnTransformEdited(EntityID entity);

    void End();

    [[nodiscard]] bool     IsActive() const { return m_active; }
    [[nodiscard]] uint32_t BodyCount() const { return m_physicsSync.BodyCount(); }
    [[nodiscard]] uint32_t CharacterCount() const { return m_physicsSync.CharacterCount(); }
    [[nodiscard]] float    FixedStep() const;

private:
    void UpdateCameras(float deltaTime);

    IScene*       m_scene   = nullptr;
    const IInput* m_input   = nullptr;
    IPhysics*     m_physics = nullptr;
    PhysicsSync   m_physicsSync;
    bool          m_active = false;

    bool     m_hasGravity  = false;
    vec3     m_gravity     = {};
    uint32_t m_stepRate    = 0;
    float    m_accumulator = 0.f; // frame time not yet simulated (fixed steps)
};