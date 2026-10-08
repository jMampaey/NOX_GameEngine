#include "physics_module.hpp"
#include "math.hpp"
#include <cstdio>
#include <ranges>
#include <thread>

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

    // Job system — one worker per hardware thread, minus the main thread,
    // which also executes jobs while it waits in Update.
    // hardware_concurrency() may return 0 when the count can't be determined;
    // subtracting 1 from that must not happen (unsigned 0 - 1 wraps to
    // UINT_MAX), so fall back to a single worker instead. On a single-core
    // machine this gives 0 workers, which is valid: the main thread does all
    // the work.
    const unsigned hardwareThreads = std::thread::hardware_concurrency();
    const int      workerThreads   = hardwareThreads == 0 ? 1 : static_cast<int>(hardwareThreads - 1);
    m_jobSystem = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerThreads);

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
    // is_static wins over is_kinematic. Kinematic bodies live on the DYNAMIC
    // (moving) layer so they collide with dynamic bodies; Jolt itself skips
    // kinematic-vs-static pairs since neither side can respond.
    const JPH::ObjectLayer layer = desc.is_static ? Layers::STATIC : Layers::DYNAMIC;

    JPH::EMotionType motion = JPH::EMotionType::Dynamic;
    if (desc.is_static)         motion = JPH::EMotionType::Static;
    else if (desc.is_kinematic) motion = JPH::EMotionType::Kinematic;

    // Convert Euler degrees to a Jolt quaternion
    // Jolt uses radians; our convention is degrees
    JPH::Quat rotation = JPH::Quat::sEulerAngles(JPH::Vec3(desc.rotation.x * Math::TO_RAD,
                                                           desc.rotation.y * Math::TO_RAD,
                                                           desc.rotation.z * Math::TO_RAD));

    JPH::BodyCreationSettings settings(shape, JPH::RVec3(desc.position.x, desc.position.y, desc.position.z), rotation,
                                       motion, layer);

    // Mass only matters for dynamic bodies
    if (motion == JPH::EMotionType::Dynamic) settings.mMassPropertiesOverride.mMass = desc.mass;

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
        *outRotation = {euler.GetX() * Math::TO_DEG, euler.GetY() * Math::TO_DEG, euler.GetZ() * Math::TO_DEG};
    }
}

void PhysicsModule::SetGravity(const vec3& gravity) {
    if (m_physicsSystem) m_physicsSystem->SetGravity(ToJPH(gravity));
}

void PhysicsModule::SetTransform(const BodyID id, const vec3& position, const vec3& eulerDegrees) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    const JPH::Quat rot = JPH::Quat::sEulerAngles(
        JPH::Vec3(eulerDegrees.x * Math::TO_RAD,
                  eulerDegrees.y * Math::TO_RAD,
                  eulerDegrees.z * Math::TO_RAD));

    auto& bi = m_physicsSystem->GetBodyInterface();
    bi.SetPositionAndRotation(
        it->second,
        JPH::RVec3(position.x, position.y, position.z),
        rot,
        JPH::EActivation::Activate);
    // Zero velocity so the body doesn't carry momentum from before the teleport
    bi.SetLinearVelocity(it->second, JPH::Vec3::sZero());
    bi.SetAngularVelocity(it->second, JPH::Vec3::sZero());
}

uint32_t PhysicsModule::GetDebugBodies(DebugBodyInfo* outBuffer, const uint32_t maxCount) {
    if (!m_physicsSystem || !outBuffer || maxCount == 0) return 0;

    const auto& bi = m_physicsSystem->GetBodyInterface();
    uint32_t count = 0;

    for (const auto& [noxId, joltId] : m_bodies) {
        if (count >= maxCount) break;

        DebugBodyInfo& info = outBuffer[count];

        // Position
        const JPH::RVec3 pos = bi.GetPosition(joltId);
        info.position = {pos.GetX(), pos.GetY(), pos.GetZ()};

        // Rotation (quaternion → Euler degrees, same convention as GetTransform)
        const JPH::Quat  q     = bi.GetRotation(joltId);
        const JPH::Vec3  euler = q.GetEulerAngles();
        info.eulerDegrees = {euler.GetX() * Math::TO_DEG, euler.GetY() * Math::TO_DEG, euler.GetZ() * Math::TO_DEG};

        // Motion type
        switch (bi.GetMotionType(joltId)) {
            case JPH::EMotionType::Static:    info.motionType = MotionType::Static;    break;
            case JPH::EMotionType::Kinematic: info.motionType = MotionType::Kinematic; break;
            case JPH::EMotionType::Dynamic:
            default:                          info.motionType = MotionType::Dynamic;   break;
        }

        // Shape type and half-extents — use GetSubType() since Box/Sphere/Capsule
        // are EShapeSubType values, not top-level EShapeType values in this Jolt version.
        const JPH::Shape* shape = bi.GetShape(joltId).GetPtr();
        switch (shape->GetSubType()) {
            case JPH::EShapeSubType::Box: {
                const auto* box = static_cast<const JPH::BoxShape*>(shape);
                const JPH::Vec3 he = box->GetHalfExtent();
                info.shape       = ShapeType::Box;
                info.halfExtents = {he.GetX(), he.GetY(), he.GetZ()};
                break;
            }
            case JPH::EShapeSubType::Sphere: {
                const auto* sphere = static_cast<const JPH::SphereShape*>(shape);
                const float r = sphere->GetRadius();
                info.shape       = ShapeType::Sphere;
                info.halfExtents = {r, r, r}; // draw as a cube approximation
                break;
            }
            case JPH::EShapeSubType::Capsule: {
                const auto* capsule = static_cast<const JPH::CapsuleShape*>(shape);
                const float r  = capsule->GetRadius();
                const float hh = capsule->GetHalfHeightOfCylinder();
                info.shape       = ShapeType::Capsule;
                info.halfExtents = {r, hh + r, r}; // box that encloses the capsule
                break;
            }
            default:
                info.shape       = ShapeType::Box;
                info.halfExtents = {0.5f, 0.5f, 0.5f};
        }

        ++count;
    }

    return count;
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IPhysics* CreatePhysics() { return new PhysicsModule(); }

extern "C" __declspec(dllexport) void DestroyPhysics(const IPhysics* physics) { delete physics; }