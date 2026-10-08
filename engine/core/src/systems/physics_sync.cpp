#include "physics_sync.hpp"
#include "log.hpp"

uint32_t PhysicsSync::Begin(IScene* scene, IPhysics* physics) {
    End();
    if (!scene || !physics) return 0;

    m_scene   = scene;
    m_physics = physics;

    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> entities(total);
    const uint32_t count = total > 0 ? scene->GetAllEntities(entities.data(), total) : 0;

    // Only root entities are simulated (Decision 9): a parented body would need
    // its world transform decomposed and written back as a local one
    std::vector<EntityID> roots(count);
    roots.resize(count > 0 ? scene->GetRootEntities(roots.data(), count) : 0);
    auto isRoot = [&roots](const EntityID e) {
        for (const EntityID root : roots)
            if (root == e) return true;
        return false;
    };

    for (uint32_t i = 0; i < count; ++i) {
        const EntityID entity = entities[i];

        RigidBodyDesc rb;
        if (!scene->GetRigidBody(entity, &rb)) continue;

        if (!isRoot(entity)) {
            char name[64];
            scene->GetEntityName(entity, name, sizeof(name));
            Log::Warning("[PhysicsSync] '{}' has a rigidbody but a parent - only root entities are simulated", name);
            continue;
        }

        vec3 position, rotation, scale;
        scene->GetLocalTransform(entity, &position, &rotation, &scale);

        BodyDesc desc;
        desc.shape        = rb.shape;
        desc.position     = position;
        desc.rotation     = rotation;
        desc.half_extents = rb.halfExtents;
        desc.radius       = rb.radius;
        desc.half_height  = rb.halfHeight;
        desc.mass         = rb.mass;
        desc.is_static    = rb.motion == MotionType::Static;
        desc.is_kinematic = rb.motion == MotionType::Kinematic;
        desc.layer        = rb.layer; // Auto is resolved by the physics module (Phase 29)

        const BodyID body = physics->CreateBody(desc);
        if (body == INVALID_BODY) {
            Log::Warning("[PhysicsSync] body creation failed for entity {}", entity);
            continue;
        }
        m_bodies.push_back({entity, body, rb.motion});
    }

    return static_cast<uint32_t>(m_bodies.size());
}

void PhysicsSync::Step(const float deltaTime) {
    if (!m_physics) return;

    m_physics->Step(deltaTime);

    // Physics drives dynamic bodies; static and kinematic entities stay as authored
    for (const Binding& binding : m_bodies) {
        if (binding.motion != MotionType::Dynamic) continue;
        vec3 position, rotation;
        m_physics->GetTransform(binding.body, &position, &rotation);
        m_scene->SetLocalPosition(binding.entity, position);
        m_scene->SetLocalRotation(binding.entity, rotation);
    }
}

void PhysicsSync::OnTransformEdited(const EntityID entity) {
    if (!m_physics) return;
    const BodyID body = BodyOf(entity);
    if (body == INVALID_BODY) return;

    vec3 position, rotation, scale;
    m_scene->GetLocalTransform(entity, &position, &rotation, &scale);
    m_physics->SetTransform(body, position, rotation);
}

void PhysicsSync::End() {
    if (m_physics)
        for (const Binding& binding : m_bodies) m_physics->DestroyBody(binding.body);
    m_bodies.clear();
    m_scene   = nullptr;
    m_physics = nullptr;
}

BodyID PhysicsSync::BodyOf(const EntityID entity) const {
    for (const Binding& binding : m_bodies)
        if (binding.entity == entity) return binding.body;
    return INVALID_BODY;
}