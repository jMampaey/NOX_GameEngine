#include "physics_module.hpp"
#include <cstdio>
#include <ranges>

// ── Jolt global init guard ─────────────────────────────────────────────────
bool PhysicsModule::s_joltInitialised = false;

// ── IModule ────────────────────────────────────────────────────────────────

void PhysicsModule::Shutdown() {
    if (!m_physicsSystem) return;

    // Remove all bodies before destroying the system
    for (auto& jphId: m_bodies | std::views::values) {
        auto& bodyInterface = m_physicsSystem->GetBodyInterface();
        bodyInterface.RemoveBody(jphId);
        bodyInterface.DestroyBody(jphId);
    }
    m_bodies.clear();

    delete m_physicsSystem;
    m_physicsSystem = nullptr;
    delete m_jobSystem;
    m_jobSystem = nullptr;
    delete m_tempAllocator;
    m_tempAllocator = nullptr;

    // Note: we intentionally do NOT delete JPH::Factory::sInstance or call
    // JPH::UnregisterTypes() here because multiple PhysicsModule instances
    // (e.g. in tests) share the global Jolt state guarded by s_joltInitialised.
    // A real shipping engine would do a proper ref-count here.
}

bool PhysicsModule::Init(const vec3& gravity) {
    // Jolt global init — must happen exactly once per process
    if (!s_joltInitialised) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        s_joltInitialised = true;
    }

    // Temp allocator — 10 MB is Jolt's recommended starting point
    m_tempAllocator = new JPH::TempAllocatorImpl(10 * 1024 * 1024);

    // Job system — use up to 4 threads (sensible default for a dev machine)
    m_jobSystem = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                               static_cast<int>(std::thread::hardware_concurrency()) - 1);

    // Physics system
    // Max bodies, mutexes, body pairs, contact constraints — Jolt defaults
    m_physicsSystem = new JPH::PhysicsSystem();
    m_physicsSystem->Init(1024, // max bodies
                          0, // num body mutexes (0 = auto)
                          1024, // max body pairs
                          1024, // max contact constraints
                          m_bpLayerInterface, m_objVsBpFilter, m_objLayerFilter);

    m_physicsSystem->SetGravity(ToJPH(gravity));

    printf("Physics: initialised (gravity %.1f, %.1f, %.1f)\n", gravity.x, gravity.y, gravity.z);

    return true;
}

// ── IPhysics ───────────────────────────────────────────────────────────────

void PhysicsModule::Step(const float dt) {
    if (!m_physicsSystem) return;

    // Jolt recommends a fixed collision step count relative to dt.
    // 1 step per frame is fine for 60 Hz; increase for slower frame rates.
    constexpr auto k_collision_steps = 1;
    m_physicsSystem->Update(dt, k_collision_steps, m_tempAllocator, m_jobSystem);
}

BodyID PhysicsModule::CreateBody(const BodyDesc& desc) {
    if (!m_physicsSystem) {
        printf("Physics: CreateBody called before Init\n");
        return INVALID_BODY;
    }

    // ── Build the Jolt shape ───────────────────────────────────────────────
    JPH::RefConst<JPH::Shape> shape;

    switch (desc.shape) {
        case ShapeType::Box: {
            JPH::BoxShapeSettings settings{JPH::Vec3(desc.half_extents.x, desc.half_extents.y, desc.half_extents.z)};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: BoxShape creation failed: %s\n", result.GetError().c_str());
                return INVALID_BODY;
            }
            shape = result.Get();
            break;
        }

        case ShapeType::Sphere: {
            JPH::SphereShapeSettings settings{desc.radius};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: SphereShape creation failed: %s\n", result.GetError().c_str());
                return INVALID_BODY;
            }
            shape = result.Get();
            break;
        }

        case ShapeType::Capsule: {
            JPH::CapsuleShapeSettings settings{desc.half_height, desc.radius};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: CapsuleShape creation failed: %s\n", result.GetError().c_str());
                return INVALID_BODY;
            }
            shape = result.Get();
            break;
        }

        default: printf("Physics: unknown ShapeType\n");
            return INVALID_BODY;
    }

    // ── Build the Jolt body ────────────────────────────────────────────────
    const JPH::ObjectLayer layer = desc.is_static ? Layers::STATIC : Layers::DYNAMIC;

    const JPH::EMotionType motion = desc.is_static ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic;

    // Convert Euler degrees to a Jolt quaternion
    // Jolt uses radians; our convention is degrees
    constexpr float k_to_rad = 3.14159265f / 180.f;
    JPH::Quat rotation = JPH::Quat::sEulerAngles(JPH::Vec3(desc.rotation.x * k_to_rad, desc.rotation.y * k_to_rad,
                                                           desc.rotation.z * k_to_rad));

    JPH::BodyCreationSettings settings(shape, JPH::RVec3(desc.position.x, desc.position.y, desc.position.z), rotation,
                                       motion, layer);

    if (!desc.is_static) settings.mMassPropertiesOverride.mMass = desc.mass;

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    JPH::Body* body = bodyInterface.CreateBody(settings);

    if (!body) {
        printf("Physics: body creation failed (body limit reached?)\n");
        return INVALID_BODY;
    }

    bodyInterface.AddBody(body->GetID(), JPH::EActivation::Activate);

    // Register in our lookup table
    const BodyID noxId = m_nextBodyID++;
    m_bodies[noxId] = body->GetID();

    return noxId;
}

void PhysicsModule::DestroyBody(const BodyID id) {
    if (id == INVALID_BODY) return;

    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    bodyInterface.RemoveBody(it->second);
    bodyInterface.DestroyBody(it->second);
    m_bodies.erase(it);
}

void PhysicsModule::SetVelocity(const BodyID id, const vec3& linear) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    m_physicsSystem->GetBodyInterface().SetLinearVelocity(it->second, ToJPH(linear));
}

void PhysicsModule::SetTransform(const BodyID id, const vec3& position, const vec3& rotation) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();

    // Convert Euler degrees to Jolt quaternion — same convention as CreateBody
    constexpr float k_to_rad = 3.14159265f / 180.f;
    const JPH::Quat q = JPH::Quat::sEulerAngles(
        JPH::Vec3(rotation.x * k_to_rad, rotation.y * k_to_rad, rotation.z * k_to_rad));

    bodyInterface.SetPositionAndRotation(
        it->second,
        JPH::RVec3(position.x, position.y, position.z),
        q,
        JPH::EActivation::Activate);

    // Zero velocity so the body doesn't carry momentum from its old position
    bodyInterface.SetLinearVelocity(it->second,  JPH::Vec3::sZero());
    bodyInterface.SetAngularVelocity(it->second, JPH::Vec3::sZero());
}

void PhysicsModule::GetTransform(const BodyID id, vec3* outPosition, vec3* outRotation) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    const auto& bodyInterface = m_physicsSystem->GetBodyInterface();

    if (outPosition) {
        const JPH::RVec3 pos = bodyInterface.GetPosition(it->second);
        *outPosition = {pos.GetX(), pos.GetY(), pos.GetZ()};
    }

    if (outRotation) {
        // Convert quaternion back to Euler degrees
        const JPH::Quat q = bodyInterface.GetRotation(it->second);
        const JPH::Vec3 euler = q.GetEulerAngles();
        constexpr float k_to_deg = 180.f / 3.14159265f;
        *outRotation = {euler.GetX() * k_to_deg, euler.GetY() * k_to_deg, euler.GetZ() * k_to_deg};
    }
}

void PhysicsModule::SetGravity(const vec3& gravity) {
    if (m_physicsSystem) m_physicsSystem->SetGravity(ToJPH(gravity));
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IPhysics* CreatePhysics() { return new PhysicsModule(); }

extern "C" __declspec(dllexport) void DestroyPhysics(const IPhysics* physics) { delete physics; }