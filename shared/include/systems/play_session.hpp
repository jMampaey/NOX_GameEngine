#pragma once

#include "animation_system.hpp"
#include "i_game_module.hpp"
#include "i_input.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "physics_sync.hpp"
#include "types.hpp"

/// @file
/// A scene being simulated: fixed physics steps, the game update, animation and the follow cameras.

/// A scene being simulated: physics bodies, fixed physics steps, the game update, animation and the follow cameras.
///
/// Everything "playing" means, without the editor's Edit / Play / Paused state
/// machine or its snapshot. The editor's PlayController is built on top of
/// it; game.exe uses it directly.
///
/// | Call       | What it does |
/// |------------|--------------|
/// | Begin()    | Applies the project gravity and collision matrix (if set), creates the bodies and characters (PhysicsSync) and starts the session. |
/// | Tick()     | Once per frame: as many fixed physics steps as the frame time needs (at most #kMaxStepsPerFrame), then `game->Update(dt)` once with the real frame time, then animation, then the follow cameras. |
/// | StepOnce() | Exactly one fixed step and one game update (the editor's Step button while paused), then animation and the follow cameras. |
/// | End()      | Destroys the bodies and characters and drops the poses. The scene is left as it is; restoring it is the caller's business. |
///
/// Characters move inside the fixed steps, so what the game sets in Update of
/// frame N is used by the steps of frame N+1. Animation (AnimationSystem, D6)
/// runs after the game update, so a clip the game picks is used the same
/// frame. The follow cameras (CameraRig) update last, so they see where the
/// characters ended up.
///
/// **Step rate.** With `stepRate > 0`, physics runs in steps of `1/stepRate`
/// seconds whatever the frame rate. A tiny tolerance keeps 60 fps at 60 Hz from
/// skipping a step to float rounding; after a hitch, the backlog is dropped
/// instead of running dozens of steps in one frame. With `stepRate == 0`,
/// there is one step of the frame's length.
///
/// Part of engine.systems.objects (editor, tests and game.exe, never
/// game.dll). Main thread only.
class PlaySession {
public:
    /// Step length used by StepOnce() when the step rate is 0.
    static constexpr float    kDefaultStepTime  = 1.f / 60.f;
    /// Maximum fixed steps per Tick(); the rest of the backlog is dropped.
    static constexpr uint32_t kMaxStepsPerFrame = 8;

    PlaySession() = default;

    /// Calls End().
    ~PlaySession() { End(); }

    PlaySession(const PlaySession&)            = delete;
    PlaySession& operator=(const PlaySession&) = delete;

    /// Sets the project's physics settings.
    ///
    /// Gravity is applied by Begin(), and right away if it changes while a
    /// session is active (bodies and characters alike).
    /// @param gravity  World gravity.
    /// @param stepRate Fixed steps per second, or 0 for one step per frame.
    void SetPhysicsSettings(const vec3& gravity, uint32_t stepRate);

    /// Sets which collision layers collide (the project's collision settings).
    ///
    /// Applied by Begin(), and right away if it changes while a session is
    /// active. Until it is first called, the physics world keeps whatever
    /// matrix it has.
    /// @param matrix The collision matrix.
    void SetCollisionMatrix(const CollisionMatrix& matrix);

    /// Sets the input the follow cameras read their Look actions from.
    ///
    /// Optional: without it, or while it is disabled, the cameras only follow
    /// their target and can't be turned.
    /// @param input The input module, or null.
    void SetInput(const IInput* input) { m_input = input; }

    /// Sets the animation update run after the game update.
    ///
    /// Optional: without it, nox.Animator components don't play. Usually
    /// EngineHost::animation.
    /// @param animation The animation system, or null.
    void SetAnimation(AnimationSystem* animation) { m_animation = animation; }

    /// Sets the bus collision events (physics_events.hpp) are published on.
    ///
    /// Optional: without it, contacts are dropped. Usually EngineHost::eventBus.
    /// @param events The bus, or null.
    void SetEventBus(EventBus* events) { m_physicsSync.SetEventBus(events); }

    /// Starts the session, ending a previous one first.
    ///
    /// Works with a null @p physics: nothing simulates, the game still updates.
    /// @param scene   Scene to simulate.
    /// @param physics Physics world, or null.
    /// @return Number of physics bodies created.
    uint32_t Begin(IScene* scene, IPhysics* physics);

    /// Advances the session by one frame. No-op when not active.
    /// @param deltaTime Frame time in seconds.
    /// @param game      Game to update once, or null.
    void Tick(float deltaTime, IGameModule* game);

    /// Runs one fixed step, one game update, animation and the cameras. No-op when not active.
    /// @param game Game to update, or null.
    void StepOnce(IGameModule* game);

    /// Teleports the body or character of an entity that was moved by hand (inspector, gizmo).
    /// @param entity The entity that was moved.
    void OnTransformEdited(EntityID entity);

    /// Destroys the bodies and characters, drops the poses and stops the session.
    void End();

    /// @return True between Begin() and End().
    [[nodiscard]] bool     IsActive() const { return m_active; }
    /// @return Number of physics bodies in the session.
    [[nodiscard]] uint32_t BodyCount() const { return m_physicsSync.BodyCount(); }
    /// @return Number of characters in the session.
    [[nodiscard]] uint32_t CharacterCount() const { return m_physicsSync.CharacterCount(); }

    /// Returns the length of one fixed step.
    /// @return `1 / stepRate` seconds, or #kDefaultStepTime when the step rate is 0.
    [[nodiscard]] float    FixedStep() const;

    /// CPU time the last Tick() or StepOnce() spent in physics steps, for the
    /// stats overlay.
    /// @return Milliseconds in PhysicsSync::Step (characters, the world step,
    ///         the write-back and the collision events with their subscribers);
    ///         0 when no step ran.
    [[nodiscard]] float    LastPhysicsMs() const { return m_physicsMs; }
    /// Physics steps the last Tick() or StepOnce() ran, for the stats overlay.
    /// @return 0 to kMaxStepsPerFrame.
    [[nodiscard]] uint32_t LastPhysicsSteps() const { return m_physicsSteps; }

private:
    void UpdateAfterGame(float deltaTime);
    void TimedStep(float deltaTime); // one PhysicsSync::Step, timed into m_physicsMs

    IScene*          m_scene     = nullptr;
    const IInput*    m_input     = nullptr;
    IPhysics*        m_physics   = nullptr;
    AnimationSystem* m_animation = nullptr;
    PhysicsSync      m_physicsSync;
    bool             m_active = false;

    bool     m_hasGravity  = false;
    vec3     m_gravity     = {};
    uint32_t m_stepRate    = 0;
    bool            m_hasCollisionMatrix = false;
    CollisionMatrix m_collisionMatrix;
    float    m_accumulator = 0.f; // frame time not yet simulated (fixed steps)
    float    m_physicsMs    = 0.f; // see LastPhysicsMs
    uint32_t m_physicsSteps = 0;
};