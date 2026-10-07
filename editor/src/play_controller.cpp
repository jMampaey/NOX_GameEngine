#include "play_controller.hpp"
#include "scene_assets.hpp"
#include "scene_serializer.hpp"
#include "log.hpp"

void PlayController::Init(IScene* scene, IPhysics* physics, MaterialRegistry* materials, MeshRegistry* meshes,
                          TextureRegistry* textures) {
    m_scene     = scene;
    m_physics   = physics;
    m_materials = materials;
    m_meshes    = meshes;
    m_textures  = textures;
}

bool PlayController::Play() {
    if (m_mode != Mode::Edit || !m_scene) return false;

    // Snapshot first: if it can't be taken, Stop couldn't restore anything
    if (const SceneResult saved = SceneSerializer::SaveToString(m_snapshot, m_scene); !saved.ok) {
        Log::Error("Play: could not snapshot the scene ({}) - staying in Edit mode", saved.message);
        m_snapshot.clear();
        return false;
    }

    if (m_hasGravity && m_physics) m_physics->SetGravity(m_gravity);
    m_accumulator = 0.f;

    const uint32_t bodies = m_physicsSync.Begin(m_scene, m_physics);
    m_mode          = Mode::Play;
    m_stepRequested = false;
    Log::Info("Play: started ({} physics bodies)", bodies);
    return true;
}

void PlayController::Pause() {
    if (m_mode == Mode::Play) m_mode = Mode::Paused;
}

void PlayController::Resume() {
    if (m_mode == Mode::Paused) m_mode = Mode::Play;
}

void PlayController::StepOnce() {
    if (m_mode == Mode::Paused) m_stepRequested = true;
}

void PlayController::Stop() {
    if (m_mode == Mode::Edit) return;

    m_physicsSync.End();

    // Everything that happened while playing is discarded (Decision 8)
    if (const SceneResult restored =
            SceneSerializer::LoadFromString(m_snapshot.data(), m_snapshot.size(), m_scene);
        !restored.ok) {
        // Can't happen for a snapshot this build just wrote — but never leave
        // the editor in Play mode because of it
        Log::Error("Stop: could not restore the scene ({})", restored.message);
    }
    SceneAssets::EnsureLoaded(m_scene, m_materials, m_meshes, m_textures);

    m_snapshot.clear();
    m_snapshot.shrink_to_fit();
    m_mode          = Mode::Edit;
    m_stepRequested = false;
    Log::Info("Play: stopped - scene restored");

    if (onSceneRestored) onSceneRestored();
}

void PlayController::SetPhysicsSettings(const vec3& gravity, const uint32_t stepRate) {
    const bool changed = !m_hasGravity || gravity.x != m_gravity.x || gravity.y != m_gravity.y ||
                         gravity.z != m_gravity.z;
    m_hasGravity = true;
    m_gravity    = gravity;
    m_stepRate   = stepRate;
    if (changed && m_mode != Mode::Edit && m_physics) m_physics->SetGravity(gravity);
}

void PlayController::Update(const float deltaTime, IGameModule* game) {
    const float fixedStep = m_stepRate > 0 ? 1.f / static_cast<float>(m_stepRate) : kStepDeltaTime;

    if (m_mode == Mode::Paused && m_stepRequested) {
        // One frame forward: one physics step
        m_stepRequested = false;
        m_physicsSync.Step(fixedStep);
        if (game) game->Update(fixedStep);
        return;
    }
    if (m_mode != Mode::Play) return; // Edit, or paused without a step: nothing simulates

    if (m_stepRate == 0) { // variable: one step of the frame's length
        m_physicsSync.Step(deltaTime);
        if (game) game->Update(deltaTime);
        return;
    }

    // Fixed steps: the simulation runs at stepRate whatever the frame rate.
    // A tiny tolerance keeps 60 fps at 60 Hz from skipping a step to float
    // rounding; after a long frame (a hitch) the backlog is dropped instead
    // of running dozens of steps in one frame.
    m_accumulator += deltaTime;
    uint32_t steps = 0;
    while (m_accumulator >= fixedStep * 0.999f && steps < kMaxStepsPerFrame) {
        m_physicsSync.Step(fixedStep);
        m_accumulator -= fixedStep;
        ++steps;
    }
    if (steps == kMaxStepsPerFrame) m_accumulator = 0.f;
    if (m_accumulator < 0.f) m_accumulator = 0.f;

    if (game) game->Update(deltaTime); // game code runs once per frame
}

void PlayController::OnTransformEdited(const EntityID entity) {
    if (m_mode == Mode::Edit) return;
    m_physicsSync.OnTransformEdited(entity);
}