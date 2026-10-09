#include "play_controller.hpp"
#include "scene_assets.hpp"
#include "scene_serializer.hpp"
#include "log.hpp"

void PlayController::Init(IScene* scene, IPhysics* physics, MaterialRegistry* materials, MeshRegistry* meshes,
                          TextureRegistry* textures, const IInput* input) {
    m_scene     = scene;
    m_physics   = physics;
    m_materials = materials;
    m_meshes    = meshes;
    m_textures  = textures;
    m_session.SetInput(input); // follow cameras' Look (Phase 29)
}

void PlayController::SetPhysicsSettings(const vec3& gravity, const uint32_t stepRate) {
    m_session.SetPhysicsSettings(gravity, stepRate);
}

bool PlayController::Play() {
    if (m_mode != Mode::Edit || !m_scene) return false;

    // Snapshot first: if it can't be taken, Stop couldn't restore anything
    if (const SceneResult saved = SceneSerializer::SaveToString(m_snapshot, m_scene); !saved.ok) {
        Log::Error("Play: could not snapshot the scene ({}) - staying in Edit mode", saved.message);
        m_snapshot.clear();
        return false;
    }

    const uint32_t bodies = m_session.Begin(m_scene, m_physics);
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

    m_session.End();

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

void PlayController::Update(const float deltaTime, IGameModule* game) {
    if (m_mode == Mode::Paused && m_stepRequested) {
        m_stepRequested = false;
        m_session.StepOnce(game); // one frame forward: one fixed physics step
        return;
    }
    if (m_mode != Mode::Play) return; // Edit, or paused without a step: nothing simulates

    m_session.Tick(deltaTime, game);
}

void PlayController::OnTransformEdited(const EntityID entity) {
    if (m_mode == Mode::Edit) return;
    m_session.OnTransformEdited(entity);
}