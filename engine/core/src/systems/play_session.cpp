#include "play_session.hpp"
#include "camera_rig.hpp"

#include <chrono>

void PlaySession::SetPhysicsSettings(const vec3& gravity, const uint32_t stepRate) {
    const bool changed = !m_hasGravity || gravity.x != m_gravity.x || gravity.y != m_gravity.y ||
                         gravity.z != m_gravity.z;
    m_hasGravity = true;
    m_gravity    = gravity;
    m_stepRate   = stepRate;
    m_physicsSync.SetGravity(gravity); // characters fall with it too (Phase 29)
    if (changed && m_active && m_physics) m_physics->SetGravity(gravity);
}

void PlaySession::SetCollisionMatrix(const CollisionMatrix& matrix) {
    const bool changed   = !m_hasCollisionMatrix || matrix != m_collisionMatrix;
    m_hasCollisionMatrix = true;
    m_collisionMatrix    = matrix;
    if (changed && m_active && m_physics) m_physics->SetCollisionMatrix(matrix);
}

uint32_t PlaySession::Begin(IScene* scene, IPhysics* physics) {
    End();

    m_scene   = scene;
    m_physics = physics;
    if (m_hasGravity && m_physics) m_physics->SetGravity(m_gravity);
    if (m_hasCollisionMatrix && m_physics) m_physics->SetCollisionMatrix(m_collisionMatrix);
    m_accumulator = 0.f;
    if (m_animation) m_animation->Clear(); // no pose left over from another scene

    const uint32_t bodies = m_physicsSync.Begin(scene, physics);
    m_active              = true;
    return bodies;
}

void PlaySession::TimedStep(const float deltaTime) {
    const auto start = std::chrono::steady_clock::now();
    m_physicsSync.Step(deltaTime);
    m_physicsMs += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    ++m_physicsSteps;
}

float PlaySession::FixedStep() const {
    return m_stepRate > 0 ? 1.f / static_cast<float>(m_stepRate) : kDefaultStepTime;
}

void PlaySession::Tick(const float deltaTime, IGameModule* game) {
    m_physicsMs    = 0.f; // this frame's physics time (stats overlay)
    m_physicsSteps = 0;
    if (!m_active) return;

    if (m_stepRate == 0) { // variable: one step of the frame's length
        TimedStep(deltaTime);
        if (game) game->Update(deltaTime);
        UpdateAfterGame(deltaTime);
        return;
    }

    const float fixedStep = FixedStep();
    m_accumulator += deltaTime;
    uint32_t steps = 0;
    while (m_accumulator >= fixedStep * 0.999f && steps < kMaxStepsPerFrame) {
        TimedStep(fixedStep);
        m_accumulator -= fixedStep;
        ++steps;
    }
    if (steps == kMaxStepsPerFrame) m_accumulator = 0.f; // drop the backlog after a hitch
    if (m_accumulator < 0.f) m_accumulator = 0.f;

    if (game) game->Update(deltaTime); // game code runs once per frame
    UpdateAfterGame(deltaTime);
}

void PlaySession::StepOnce(IGameModule* game) {
    m_physicsMs    = 0.f;
    m_physicsSteps = 0;
    if (!m_active) return;
    const float fixedStep = FixedStep();
    TimedStep(fixedStep);
    if (game) game->Update(fixedStep);
    UpdateAfterGame(fixedStep);
}

// After the game update, every frame (not in the fixed step). Animation
// first (D6): a clip the game picked this frame is used this frame. Then
// the cameras: the character has moved already, and the camera stays smooth
// at any frame rate.
void PlaySession::UpdateAfterGame(const float deltaTime) {
    if (m_animation) m_animation->Update(m_scene, deltaTime);
    CameraRig::Update(m_scene, m_physics, m_input, deltaTime);
}

void PlaySession::OnTransformEdited(const EntityID entity) {
    if (m_active) m_physicsSync.OnTransformEdited(entity);
}

void PlaySession::End() {
    m_physicsSync.End();
    if (m_active && m_animation) m_animation->Clear();
    m_scene       = nullptr;
    m_physics     = nullptr;
    m_active      = false;
    m_accumulator = 0.f;
}