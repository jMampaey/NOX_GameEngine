#include "physics_module.hpp"
#include "math.hpp"

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ranges>
#include <thread>
#include <vector>

// ── Jolt global init guard ─────────────────────────────────────────────────
bool PhysicsModule::s_joltInitialised = false;

// ── IModule ────────────────────────────────────────────────────────────────

void PhysicsModule::Shutdown() {
    if (!m_physicsSystem) return;

    // Characters first: destroying a CharacterVirtual removes its inner body,
    // which needs the physics system to still exist
    m_characters.clear();
    m_contacts.Clear();

    // Remove all bodies before destroying the system
    for (auto& jphId: m_bodies | std::views::values) {
        auto& bodyInterface = m_physicsSystem->GetBodyInterface();
        bodyInterface.RemoveBody(jphId);
        bodyInterface.DestroyBody(jphId);
    }
    m_bodies.clear();
    m_bodyByJolt.clear();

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
    m_physicsSystem->SetContactListener(&m_contacts);
    m_contacts.SetBodyInterface(&m_physicsSystem->GetBodyInterfaceNoLock()); // bodies are locked in the callbacks

    // Continuous collision (LinearCast, see CreateBody) only kicks in once a
    // body moves more than this fraction of its inner radius per step. Jolt's
    // default 0.75 means a 1 m box needs 22 m/s at 60 Hz - far too late: at
    // 8 m/s it still sank 14 cm into a character. 0.05 starts sweeping at a
    // couple of cm per step, which is only fast-moving bodies anyway.
    JPH::PhysicsSettings physicsSettings = m_physicsSystem->GetPhysicsSettings();
    physicsSettings.mLinearCastThreshold = 0.05f;
    m_physicsSystem->SetPhysicsSettings(physicsSettings);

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
    m_contacts.AfterStep();
}

JPH::Quat PhysicsModule::ToJoltRotation(const vec3& eulerDegrees) {
    // Jolt uses radians; our convention is degrees
    return JPH::Quat::sEulerAngles(JPH::Vec3(eulerDegrees.x * Math::TO_RAD, eulerDegrees.y * Math::TO_RAD,
                                             eulerDegrees.z * Math::TO_RAD));
}

JPH::RefConst<JPH::Shape> PhysicsModule::MakeShape(const ShapeType type, const vec3& halfExtents,
                                                   const float radius, const float halfHeight) {
    switch (type) {
        case ShapeType::Box: {
            JPH::BoxShapeSettings settings{JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z)};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: BoxShape creation failed: %s\n", result.GetError().c_str());
                return nullptr;
            }
            return result.Get();
        }

        case ShapeType::Sphere: {
            JPH::SphereShapeSettings settings{radius};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: SphereShape creation failed: %s\n", result.GetError().c_str());
                return nullptr;
            }
            return result.Get();
        }

        case ShapeType::Capsule: {
            JPH::CapsuleShapeSettings settings{halfHeight, radius};
            auto result = settings.Create();
            if (result.HasError()) {
                printf("Physics: CapsuleShape creation failed: %s\n", result.GetError().c_str());
                return nullptr;
            }
            return result.Get();
        }
    }

    printf("Physics: unknown ShapeType\n");
    return nullptr;
}

BodyID PhysicsModule::CreateBody(const BodyDesc& desc) {
    if (!m_physicsSystem) {
        printf("Physics: CreateBody called before Init\n");
        return INVALID_BODY;
    }

    // ── Build the Jolt shape ───────────────────────────────────────────────
    JPH::RefConst<JPH::Shape> shape = MakeShape(desc.shape, desc.half_extents, desc.radius, desc.half_height);
    if (!shape) return INVALID_BODY;

    // An offset collider (Demo scene, step 0b): the shape moved inside the
    // body, so the body's position stays the entity's. Jolt puts a dynamic
    // body's centre of mass at the moved shape's centre
    if (desc.offset.x != 0.f || desc.offset.y != 0.f || desc.offset.z != 0.f) {
        const JPH::ShapeSettings::ShapeResult moved =
            JPH::RotatedTranslatedShapeSettings(ToJPH(desc.offset), JPH::Quat::sIdentity(), shape).Create();
        if (moved.HasError()) {
            printf("Physics: offset shape creation failed: %s\n", moved.GetError().c_str());
            return INVALID_BODY;
        }
        shape = moved.Get();
    }

    // ── Motion type ────────────────────────────────────────────────────────
    // is_static wins over is_kinematic
    MotionType motion = MotionType::Dynamic;
    if (desc.is_static || desc.is_sensor) motion = MotionType::Static;
    else if (desc.is_kinematic)           motion = MotionType::Kinematic;

    JPH::EMotionType joltMotion = JPH::EMotionType::Dynamic;
    if (motion == MotionType::Static)         joltMotion = JPH::EMotionType::Static;
    else if (motion == MotionType::Kinematic) joltMotion = JPH::EMotionType::Kinematic;

    // ── Collision layer (Phase 29) ─────────────────────────────────────────
    // Auto: World for static bodies, Dynamic otherwise. A moving body on World
    // would fall through the level (World doesn't collide with World).
    CollisionLayer layer = ResolveLayer(desc.layer, motion);
    if (static_cast<uint32_t>(layer) >= COLLISION_LAYER_COUNT) {
        printf("Physics: unknown CollisionLayer %u - using the default for the motion type\n",
               static_cast<unsigned>(layer));
        layer = ResolveLayer(CollisionLayer::Auto, motion);
    }
    if (layer == CollisionLayer::World && motion != MotionType::Static) {
        printf("Physics: a moving body can't be on the World layer - using Dynamic\n");
        layer = CollisionLayer::Dynamic;
    }
    if (desc.is_sensor) layer = CollisionLayer::Trigger; // triggers live on their own layer

    JPH::BodyCreationSettings settings(shape, JPH::RVec3(desc.position.x, desc.position.y, desc.position.z),
                                       ToJoltRotation(desc.rotation), joltMotion, Layers::ToJolt(layer));

    // Sensor (Physics triggers and a first attack, D2): contacts are reported
    // but never solved. A static body normally only meets dynamic ones;
    // characters are kinematic inner bodies, so the sensor is asked to see
    // kinematic bodies too.
    if (desc.is_sensor) {
        settings.mIsSensor                     = true;
        settings.mCollideKinematicVsNonDynamic = true;
    }
    settings.mUserData = desc.user_data; // handed back by SweepShape (ShapeHit::userData)

    // Mass only matters for dynamic bodies. mOverrideMassProperties must be set
    // or Jolt ignores mMassPropertiesOverride and uses density 1000 kg/m^3 -
    // before Phase 29 every 1 m box weighed a tonne whatever `mass` said
    if (joltMotion == JPH::EMotionType::Dynamic) {
        settings.mOverrideMassProperties       = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = desc.mass;

        // Continuous collision for moving bodies. With the default (Discrete)
        // a body only gets a contact once it is within 2 cm of something, so
        // a fast body sinks into what it hits and is pushed out over several
        // steps - or tunnels through thin walls. LinearCast sweeps the body
        // along its velocity and stops it at the surface, once it moves more
        // than mLinearCastThreshold per step (lowered in Init). Found when
        // thrown boxes sank into characters (Phase 29): the character steps
        // out of that overlap, so the box shoved it. Cost: one shape cast per
        // fast-moving body per step - fine for a hack-and-slash's body counts.
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    JPH::Body* body = bodyInterface.CreateBody(settings);

    if (!body) {
        printf("Physics: body creation failed (body limit reached?)\n");
        return INVALID_BODY;
    }

    bodyInterface.AddBody(body->GetID(), JPH::EActivation::Activate);

    // Register in our lookup tables
    const BodyID noxId = m_nextBodyID++;
    m_bodies[noxId] = body->GetID();
    m_bodyByJolt[body->GetID().GetIndexAndSequenceNumber()] = noxId;

    return noxId;
}

void PhysicsModule::DestroyBody(const BodyID id) {
    if (id == INVALID_BODY) return;

    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    bodyInterface.RemoveBody(it->second);
    bodyInterface.DestroyBody(it->second);
    m_contacts.Forget(it->second);
    m_bodyByJolt.erase(it->second.GetIndexAndSequenceNumber());
    m_bodies.erase(it);
}

void PhysicsModule::SetVelocity(const BodyID id, const vec3& linear) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    m_physicsSystem->GetBodyInterface().SetLinearVelocity(it->second, ToJPH(linear));
}

void PhysicsModule::AddImpulse(const BodyID id, const vec3& impulse) {
    const auto it = m_bodies.find(id);
    if (it == m_bodies.end()) return;

    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    // Static and kinematic bodies have infinite mass: an impulse means nothing
    if (bodyInterface.GetMotionType(it->second) != JPH::EMotionType::Dynamic) return;
    bodyInterface.AddImpulse(it->second, ToJPH(impulse)); // wakes the body
}

void PhysicsModule::SetCollisionMatrix(const CollisionMatrix& matrix) {
    CollisionMatrix symmetric = matrix;
    if (!symmetric.IsSymmetric()) {
        printf("Physics: collision matrix isn't symmetric - a pair collides if either cell says so\n");
        for (uint32_t a = 0; a < COLLISION_LAYER_COUNT; ++a) {
            symmetric.rows[a] &= LAYER_MASK_ALL;
            for (uint32_t b = 0; b < COLLISION_LAYER_COUNT; ++b)
                if ((matrix.rows[a] >> b) & 1u) symmetric.rows[b] |= 1u << a;
        }
    }
    if (symmetric == m_collisionMatrix) return;
    m_collisionMatrix = symmetric; // the filters point at it: used from the next Step

    // A body asleep on something it no longer collides with would hang in
    // the air until something woke it
    if (!m_physicsSystem) return;
    auto& bodyInterface = m_physicsSystem->GetBodyInterface();
    for (const JPH::BodyID& joltId : m_bodies | std::views::values)
        if (bodyInterface.GetMotionType(joltId) == JPH::EMotionType::Dynamic) bodyInterface.ActivateBody(joltId);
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

    auto& bi = m_physicsSystem->GetBodyInterface();
    bi.SetPositionAndRotation(
        it->second,
        JPH::RVec3(position.x, position.y, position.z),
        ToJoltRotation(eulerDegrees),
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

        // An offset collider: report the inner shape at its moved centre
        if (shape->GetSubType() == JPH::EShapeSubType::RotatedTranslated) {
            const auto*     moved  = static_cast<const JPH::RotatedTranslatedShape*>(shape);
            const JPH::Vec3 centre = q * moved->GetPosition();
            info.position = {info.position.x + centre.GetX(), info.position.y + centre.GetY(),
                             info.position.z + centre.GetZ()};
            shape = moved->GetInnerShape();
        }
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

        info.sensor = false;
        if (const JPH::BodyLockRead lock(m_physicsSystem->GetBodyLockInterface(), joltId); lock.Succeeded())
            info.sensor = lock.GetBody().IsSensor();

        ++count;
    }

    // Characters: a kinematic capsule, centre half a height above the feet
    for (const auto& [noxId, record] : m_characters) {
        if (count >= maxCount) break;

        const JPH::RVec3 feet = record.character->GetPosition();
        const float      half = record.desc.height * 0.5f;

        DebugBodyInfo& info = outBuffer[count];
        info.position     = {feet.GetX(), feet.GetY() + half, feet.GetZ()};
        info.eulerDegrees = {};
        info.shape        = ShapeType::Capsule;
        info.halfExtents  = {record.desc.radius, half, record.desc.radius};
        info.motionType   = MotionType::Kinematic;
        info.sensor       = false;
        ++count;
    }

    return count;
}

// ── Queries (Phase 29, Decision 5) ─────────────────────────────────────────

BodyID PhysicsModule::ToNox(const JPH::BodyID& joltId) const {
    const auto it = m_bodyByJolt.find(joltId.GetIndexAndSequenceNumber());
    return it != m_bodyByJolt.end() ? it->second : INVALID_BODY;
}

CharacterID PhysicsModule::CharacterOfInnerBody(const JPH::BodyID& joltId) const {
    // A handful of characters: a linear walk is cheaper than keeping a map in sync
    for (const auto& [id, record] : m_characters)
        if (record.character->GetInnerBodyID() == joltId) return id;
    return INVALID_CHARACTER;
}

bool PhysicsModule::PrepareQuery(const vec3& dir, const float maxDistance, const LayerMask mask,
                                 JPH::Vec3& outDir) const {
    if (!m_physicsSystem || maxDistance <= 0.f || (mask & LAYER_MASK_ALL) == 0) return false;

    const float length = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (!(length > 1e-6f)) return false; // also rejects NaN
    outDir = ToJPH(dir / length);
    return true;
}

bool PhysicsModule::RayCast(const vec3& from, const vec3& dir, const float maxDistance, const LayerMask mask,
                            RayHit* hit) {
    JPH::Vec3 direction;
    if (!PrepareQuery(dir, maxDistance, mask, direction)) return false;

    // Jolt rays are origin + full-length direction; the hit fraction is
    // relative to that length
    const JPH::RRayCast ray{JPH::RVec3(from.x, from.y, from.z), direction * maxDistance};
    JPH::RayCastResult  result;
    const LayerMaskFilter layerFilter(mask);

    if (!m_physicsSystem->GetNarrowPhaseQuery().CastRay(ray, result, JPH::BroadPhaseLayerFilter{}, layerFilter))
        return false;
    if (!hit) return true;

    const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    hit->body     = ToNox(result.mBodyID);
    hit->point    = {point.GetX(), point.GetY(), point.GetZ()};
    hit->distance = result.mFraction * maxDistance;
    hit->normal   = FromJPH(-direction); // fallback if the body is gone

    // The surface normal needs the body itself
    const JPH::BodyLockRead lock(m_physicsSystem->GetBodyLockInterface(), result.mBodyID);
    if (lock.Succeeded()) hit->normal = FromJPH(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));

    return true;
}

bool PhysicsModule::SphereCast(const vec3& from, const vec3& dir, const float maxDistance, const float radius,
                               const LayerMask mask, RayHit* hit) {
    JPH::Vec3 direction;
    if (radius <= 0.f || !PrepareQuery(dir, maxDistance, mask, direction)) return false;

    const JPH::RefConst<JPH::Shape> sphere = new JPH::SphereShape(radius);
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        sphere, JPH::Vec3::sReplicate(1.f), JPH::RMat44::sTranslation(JPH::RVec3(from.x, from.y, from.z)),
        direction * maxDistance);

    // A sphere that starts inside something must still report it (distance 0):
    //  - CollideWithBackFaces: by default Jolt drops a hit whose surface faces
    //    away from the cast direction, and from inside a box every face does —
    //    so a camera starting in a wall would fly straight out through it
    //  - ReturnDeepestPoint: that hit gets a usable normal (out of the deepest
    //    penetration) instead of an arbitrary one
    JPH::ShapeCastSettings settings;
    settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mReturnDeepestPoint = true;

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    const LayerMaskFilter layerFilter(mask);

    // Base offset zero: contact points come back in world space
    m_physicsSystem->GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                     JPH::BroadPhaseLayerFilter{}, layerFilter);
    if (!collector.HadHit()) return false;
    if (!hit) return true;

    const JPH::ShapeCastResult& result = collector.mHit;
    hit->body     = ToNox(result.mBodyID2);
    hit->point    = FromJPH(result.mContactPointOn2);
    hit->distance = result.mFraction * maxDistance;

    // The penetration axis points from the sphere into the surface
    const JPH::Vec3 axis = result.mPenetrationAxis;
    hit->normal = axis.LengthSq() > 1e-12f ? FromJPH(-axis.Normalized()) : FromJPH(-direction);

    return true;
}

// ── Swept shape (Physics triggers and a first attack, D1) ──────────────────
// Jolt casts a shape along a straight line at one fixed rotation. A sword
// swing mostly turns, so the path is cut into pieces of at most
// kSweepMaxPieceDegrees: at the start of each piece the shape is overlapped
// at that piece's rotation, then cast along the piece's translation at the
// same rotation; a last overlap checks the end pose. Rotation is sampled
// every 15 degrees, translation is covered exactly.

namespace {

bool PositiveFinite(const float v) { return v > 0.f && std::isfinite(v); }

bool Finite(const vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool ValidQueryShape(const QueryShape& s) {
    switch (s.shape) {
        case ShapeType::Box:     return PositiveFinite(s.halfExtents.x) && PositiveFinite(s.halfExtents.y) &&
                                        PositiveFinite(s.halfExtents.z);
        case ShapeType::Sphere:  return PositiveFinite(s.radius);
        case ShapeType::Capsule: return PositiveFinite(s.radius) && PositiveFinite(s.halfHeight);
    }
    return false;
}

// First touch of one body during a sweep
struct SweepTouch {
    JPH::BodyID body;
    JPH::Vec3   point;
    JPH::Vec3   normal;
    float       fraction = 0.f;
};

} // namespace

uint32_t PhysicsModule::SweepShape(const QueryShape& queryShape, const vec3& fromPosition, const vec3& fromRotation,
                                   const vec3& toPosition, const vec3& toRotation, const LayerMask mask,
                                   ShapeHit* outHits, const uint32_t maxHits) {
    if (!m_physicsSystem || (mask & LAYER_MASK_ALL) == 0) return 0;
    if (!ValidQueryShape(queryShape)) return 0;
    if (!Finite(fromPosition) || !Finite(fromRotation) || !Finite(toPosition) || !Finite(toRotation)) return 0;

    const JPH::RefConst<JPH::Shape> shape =
        MakeShape(queryShape.shape, queryShape.halfExtents, queryShape.radius, queryShape.halfHeight);
    if (!shape) return 0;

    // Shortest way round: q and -q are the same rotation
    const JPH::Quat qFrom = ToJoltRotation(fromRotation).Normalized();
    JPH::Quat       qTo   = ToJoltRotation(toRotation).Normalized();
    if (qFrom.Dot(qTo) < 0.f) qTo = -qTo;

    const JPH::Vec3 pFrom = ToJPH(fromPosition);
    const JPH::Vec3 pTo   = ToJPH(toPosition);

    const float angle = 2.f * std::acos(std::clamp(qFrom.Dot(qTo), -1.f, 1.f)) * Math::TO_DEG;
    int pieces = std::max(1, static_cast<int>(std::ceil(angle / kSweepMaxPieceDegrees - 1e-4f)));
    if (pieces > kSweepMaxPieces) {
        printf("Physics: SweepShape turns %.0f degrees in one sweep - sampling it every %.0f degrees\n", angle,
               angle / kSweepMaxPieces);
        pieces = kSweepMaxPieces;
    }

    const LayerMaskFilter layerFilter(mask);
    const JPH::NarrowPhaseQuery& query = m_physicsSystem->GetNarrowPhaseQuery();

    // Things the shape is already inside count too (see SphereCast)
    JPH::CollideShapeSettings overlapSettings;
    overlapSettings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    JPH::ShapeCastSettings castSettings;
    castSettings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
    castSettings.mReturnDeepestPoint = true;

    // Earliest touch per body
    std::vector<SweepTouch> touches;
    auto record = [&touches](const JPH::BodyID& body, JPH::Vec3Arg point, JPH::Vec3Arg axis, const float fraction) {
        const JPH::Vec3 normal = axis.LengthSq() > 1e-12f ? -axis.Normalized() : JPH::Vec3::sAxisY();
        for (SweepTouch& t : touches) {
            if (t.body != body) continue;
            if (fraction < t.fraction) t = {body, point, normal, fraction};
            return;
        }
        touches.push_back({body, point, normal, fraction});
    };

    auto overlap = [&](JPH::Vec3Arg position, JPH::QuatArg rotation, const float fraction) {
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
        query.CollideShape(shape, JPH::Vec3::sReplicate(1.f),
                           JPH::RMat44::sRotationTranslation(rotation, JPH::RVec3(position)), overlapSettings,
                           JPH::RVec3::sZero(), collector, JPH::BroadPhaseLayerFilter{}, layerFilter);
        for (const JPH::CollideShapeResult& hit : collector.mHits)
            record(hit.mBodyID2, hit.mContactPointOn2, hit.mPenetrationAxis, fraction);
    };

    for (int i = 0; i < pieces; ++i) {
        const float     t0       = static_cast<float>(i) / static_cast<float>(pieces);
        const float     t1       = static_cast<float>(i + 1) / static_cast<float>(pieces);
        const JPH::Vec3 p0       = pFrom + (pTo - pFrom) * t0;
        const JPH::Vec3 p1       = pFrom + (pTo - pFrom) * t1;
        const JPH::Quat rotation = qFrom.SLERP(qTo, t0).Normalized();

        overlap(p0, rotation, t0);

        const JPH::Vec3 travel = p1 - p0;
        if (travel.LengthSq() <= 1e-12f) continue; // turning on the spot: the overlaps cover it

        const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
            shape, JPH::Vec3::sReplicate(1.f), JPH::RMat44::sRotationTranslation(rotation, JPH::RVec3(p0)), travel);
        JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector;
        query.CastShape(cast, castSettings, JPH::RVec3::sZero(), collector, JPH::BroadPhaseLayerFilter{},
                        layerFilter);
        for (const JPH::ShapeCastResult& hit : collector.mHits)
            record(hit.mBodyID2, hit.mContactPointOn2, hit.mPenetrationAxis, t0 + hit.mFraction * (t1 - t0));
    }
    overlap(pTo, qTo, 1.f);

    // Back to our handles; something that is neither (mid-teardown) is skipped
    std::vector<ShapeHit> hits;
    hits.reserve(touches.size());
    for (const SweepTouch& t : touches) {
        ShapeHit hit;
        hit.body = ToNox(t.body);
        if (hit.body == INVALID_BODY) {
            hit.character = CharacterOfInnerBody(t.body);
            if (hit.character == INVALID_CHARACTER) continue;
        }
        hit.point    = FromJPH(t.point);
        hit.normal   = FromJPH(t.normal);
        hit.fraction = t.fraction;
        hit.userData = m_physicsSystem->GetBodyInterface().GetUserData(t.body); // a character's: on its inner body
        hits.push_back(hit);
    }
    std::ranges::stable_sort(hits, {}, &ShapeHit::fraction);

    if (!outHits) return static_cast<uint32_t>(hits.size());
    const uint32_t count = std::min(static_cast<uint32_t>(hits.size()), maxHits);
    std::copy_n(hits.begin(), count, outHits);
    return count;
}

// ── Contacts (Physics triggers and a first attack, D3) ─────────────────────

uint64_t ContactQueue::Key(const JPH::BodyID& a, const JPH::BodyID& b) {
    const uint64_t x = a.GetIndexAndSequenceNumber(), y = b.GetIndexAndSequenceNumber();
    return x < y ? (x << 32) | y : (y << 32) | x;
}

bool ContactQueue::IsAwake(const JPH::BodyID& body) const {
    // Static bodies never count as active: a box asleep on the floor has neither awake
    return m_bodies && m_bodies->IsActive(body);
}

void ContactQueue::OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
                                  const JPH::ContactManifold& manifold, JPH::ContactSettings&) {
    // Worker thread: count and queue, nothing else
    const JPH::Vec3 point(manifold.GetWorldSpaceContactPointOn1(0));
    const std::scoped_lock lock(m_mutex);
    Pair& pair   = m_pairs[Key(body1.GetID(), body2.GetID())];
    pair.a       = body1.GetID();
    pair.b       = body2.GetID();
    pair.sensorA = body1.IsSensor();
    pair.sensorB = body2.IsSensor();
    if (pair.asleep) { // woke up still touching: the pair never parted
        pair.asleep     = false;
        pair.awakeSteps = 0;
        pair.contacts   = 1;
        return;
    }
    if (pair.contacts++ == 0)
        m_queue.push_back({ContactKind::Begin, pair.a, pair.b, point, manifold.mWorldSpaceNormal, pair.sensorA,
                           pair.sensorB});
}

void ContactQueue::OnContactRemoved(const JPH::SubShapeIDPair& removed) {
    const std::scoped_lock lock(m_mutex);
    const auto it = m_pairs.find(Key(removed.GetBody1ID(), removed.GetBody2ID()));
    if (it == m_pairs.end() || it->second.asleep) return; // forgotten (destroyed body), or already parked

    Pair& pair = it->second;
    if (!IsAwake(removed.GetBody1ID()) && !IsAwake(removed.GetBody2ID())) {
        pair.asleep     = true; // gone to sleep touching: park it, see the class comment
        pair.awakeSteps = 0;
        pair.contacts   = 0;
        return;
    }
    if (pair.contacts > 0 && --pair.contacts > 0) return; // other sub-shapes still touch
    m_queue.push_back(
        {ContactKind::End, pair.a, pair.b, JPH::Vec3::sZero(), JPH::Vec3::sZero(), pair.sensorA, pair.sensorB});
    m_pairs.erase(it);
}

void ContactQueue::AfterStep() {
    // Two steps' grace: a body woken by a hit during a step may only get its
    // contacts back in the next one
    constexpr uint32_t kGraceSteps = 2;

    const std::scoped_lock lock(m_mutex);
    for (auto it = m_pairs.begin(); it != m_pairs.end();) {
        Pair& pair = it->second;
        if (!pair.asleep) {
            ++it;
            continue;
        }
        if (!IsAwake(pair.a) && !IsAwake(pair.b)) {
            pair.awakeSteps = 0; // still asleep
            ++it;
            continue;
        }
        if (++pair.awakeSteps < kGraceSteps) {
            ++it;
            continue;
        }
        m_queue.push_back(
            {ContactKind::End, pair.a, pair.b, JPH::Vec3::sZero(), JPH::Vec3::sZero(), pair.sensorA, pair.sensorB});
        it = m_pairs.erase(it);
    }
}

bool ContactQueue::Pop(Entry* out) {
    const std::scoped_lock lock(m_mutex);
    if (m_queue.empty()) return false;
    *out = m_queue.front();
    m_queue.pop_front();
    return true;
}

uint32_t ContactQueue::Size() {
    const std::scoped_lock lock(m_mutex);
    return static_cast<uint32_t>(m_queue.size());
}

void ContactQueue::Forget(const JPH::BodyID& body) {
    const std::scoped_lock lock(m_mutex);
    const JPH::uint32 id = body.GetIndexAndSequenceNumber();
    std::erase_if(m_pairs, [id](const auto& entry) {
        return static_cast<JPH::uint32>(entry.first >> 32) == id || static_cast<JPH::uint32>(entry.first) == id;
    });
    std::erase_if(m_queue, [&body](const Entry& e) { return e.a == body || e.b == body; });
}

void ContactQueue::Clear() {
    const std::scoped_lock lock(m_mutex);
    m_pairs.clear();
    m_queue.clear();
}

uint32_t PhysicsModule::DrainContacts(ContactEvent* outEvents, const uint32_t maxEvents) {
    if (!outEvents) return m_contacts.Size();

    uint32_t            written = 0;
    ContactQueue::Entry entry;
    while (written < maxEvents && m_contacts.Pop(&entry)) {
        ContactEvent& event = outEvents[written];
        event.kind          = entry.kind;
        event.bodyA         = ToNox(entry.a);
        event.characterA    = event.bodyA == INVALID_BODY ? CharacterOfInnerBody(entry.a) : INVALID_CHARACTER;
        event.bodyB         = ToNox(entry.b);
        event.characterB    = event.bodyB == INVALID_BODY ? CharacterOfInnerBody(entry.b) : INVALID_CHARACTER;
        // Neither ours nor a character's (can't happen while Forget keeps up): skip it
        if ((event.bodyA == INVALID_BODY && event.characterA == INVALID_CHARACTER) ||
            (event.bodyB == INVALID_BODY && event.characterB == INVALID_CHARACTER))
            continue;
        event.sensorA = entry.sensorA;
        event.sensorB = entry.sensorB;
        event.point   = FromJPH(entry.point);
        event.normal  = FromJPH(entry.normal);
        ++written;
    }
    return written;
}

// ── Characters (Phase 29, Step 2) ──────────────────────────────────────────

namespace {

// Tuning that isn't per character (yet)
constexpr float kCharacterMass        = 70.f;   // kg, used when pushing bodies
constexpr float kCharacterMaxStrength = 500.f;  // N, the most force it pushes with
constexpr float kCharacterPadding     = 0.02f;  // m, Jolt's skin between capsule and world

} // namespace

CharacterID PhysicsModule::CreateCharacter(const CharacterDesc& desc) {
    if (!m_physicsSystem) {
        printf("Physics: CreateCharacter called before Init\n");
        return INVALID_CHARACTER;
    }
    if (!(desc.radius > 0.f) || !(desc.height >= 2.f * desc.radius)) {
        printf("Physics: CreateCharacter needs radius > 0 and height >= 2 x radius\n");
        return INVALID_CHARACTER;
    }

    CollisionLayer layer = desc.layer;
    if (static_cast<uint32_t>(layer) >= COLLISION_LAYER_COUNT || layer == CollisionLayer::World) {
        printf("Physics: a character can't be on that layer - using Character\n");
        layer = CollisionLayer::Character;
    }

    // Capsule with its bottom at the origin, so the character's position is
    // its feet. A height of exactly 2 x radius is a sphere: Jolt needs a
    // cylinder part > 0, so use a tiny one.
    const float halfCylinder = (std::max)(desc.height * 0.5f - desc.radius, 0.001f);
    const JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(halfCylinder, desc.radius);
    const JPH::RotatedTranslatedShapeSettings offset(JPH::Vec3(0.f, halfCylinder + desc.radius, 0.f),
                                                     JPH::Quat::sIdentity(), capsule);
    const JPH::ShapeSettings::ShapeResult shapeResult = offset.Create();
    if (shapeResult.HasError()) {
        printf("Physics: character shape failed: %s\n", shapeResult.GetError().c_str());
        return INVALID_CHARACTER;
    }

    JPH::CharacterVirtualSettings settings;
    settings.mShape            = shapeResult.Get();
    settings.mUp               = JPH::Vec3::sAxisY();
    settings.mMaxSlopeAngle    = desc.maxSlope * Math::TO_RAD;
    settings.mMass             = kCharacterMass;
    settings.mMaxStrength      = kCharacterMaxStrength;
    settings.mCharacterPadding = kCharacterPadding;
    // Only contacts in the bottom sphere can be "ground": the lower half of
    // the bottom hemisphere's centre plane (centre at y = radius)
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -desc.radius);
    // Inner body: lets dynamic bodies and queries collide with the character.
    // The inner body is the character's capsule grown by the padding: Jolt
    // keeps the character mCharacterPadding away from everything and steps
    // out when something is closer. With an inner body of the same size, a
    // box stopped by it touches the capsule - inside the padding - so the
    // character stepped away from every box that hit it.
    const JPH::RefConst<JPH::Shape> innerCapsule =
        new JPH::CapsuleShape(halfCylinder, desc.radius + kCharacterPadding);
    const JPH::ShapeSettings::ShapeResult innerResult =
        JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0.f, halfCylinder + desc.radius, 0.f), JPH::Quat::sIdentity(),
                                            innerCapsule).Create();
    if (innerResult.HasError()) {
        printf("Physics: character inner shape failed: %s\n", innerResult.GetError().c_str());
        return INVALID_CHARACTER;
    }
    settings.mInnerBodyShape = innerResult.Get();
    settings.mInnerBodyLayer = Layers::ToJolt(layer);

    JPH::Ref<JPH::CharacterVirtual> character = new JPH::CharacterVirtual(
        &settings, JPH::RVec3(desc.position.x, desc.position.y, desc.position.z), JPH::Quat::sIdentity(), 0,
        m_physicsSystem);
    character->SetListener(&m_characterContacts);
    // Queries hit the inner body: that is where a sweep finds the user data
    if (!character->GetInnerBodyID().IsInvalid())
        m_physicsSystem->GetBodyInterface().SetUserData(character->GetInnerBodyID(), desc.userData);

    const CharacterID id = m_nextCharacterID++;
    CharacterRecord& record = m_characters[id];
    record.character = character;
    record.desc      = desc;
    record.desc.layer = layer;
    record.layer     = Layers::ToJolt(layer);
    return id;
}

void PhysicsModule::DestroyCharacter(const CharacterID id) {
    const auto it = m_characters.find(id);
    if (it == m_characters.end()) return;
    m_contacts.Forget(it->second.character->GetInnerBodyID());
    // Dropping the last Ref destroys the CharacterVirtual and its inner body
    m_characters.erase(it);
}

void PhysicsModule::MoveCharacter(const CharacterID id, const vec3& velocity, const float deltaTime) {
    const auto it = m_characters.find(id);
    if (it == m_characters.end() || !(deltaTime > 0.f)) return;

    CharacterRecord& record = it->second;
    JPH::CharacterVirtual& character = *record.character;

    JPH::CharacterVirtual::ExtendedUpdateSettings update;
    update.mStickToFloorStepDown = JPH::Vec3(0.f, -record.desc.snapDistance, 0.f);
    update.mWalkStairsStepUp     = JPH::Vec3(0.f, record.desc.stepHeight, 0.f);

    character.SetLinearVelocity(ToJPH(velocity));

    // The character collides by the same matrix as bodies on its layer.
    // Gravity here is only used for pushing and floor sticking — the
    // velocity already contains the character's own gravity (CharacterSync)
    character.ExtendedUpdate(deltaTime, m_physicsSystem->GetGravity(), update,
                             m_physicsSystem->GetDefaultBroadPhaseLayerFilter(record.layer),
                             m_physicsSystem->GetDefaultLayerFilter(record.layer), JPH::BodyFilter{},
                             JPH::ShapeFilter{}, *m_tempAllocator);
}

void PhysicsModule::GetCharacterState(const CharacterID id, CharacterState* out) {
    if (!out) return;
    const auto it = m_characters.find(id);
    if (it == m_characters.end()) return;

    const JPH::CharacterVirtual& character = *it->second.character;
    const JPH::RVec3 position = character.GetPosition();
    out->position     = {position.GetX(), position.GetY(), position.GetZ()};
    out->velocity     = FromJPH(character.GetLinearVelocity());
    out->groundNormal = FromJPH(character.GetGroundNormal());

    switch (character.GetGroundState()) {
        case JPH::CharacterBase::EGroundState::OnGround:      out->ground = GroundState::OnGround;      break;
        case JPH::CharacterBase::EGroundState::OnSteepGround: out->ground = GroundState::OnSteepGround; break;
        default:                                              out->ground = GroundState::InAir;         break;
    }
    if (out->ground == GroundState::InAir) out->groundNormal = {};
}

void PhysicsModule::SetCharacterPosition(const CharacterID id, const vec3& position) {
    const auto it = m_characters.find(id);
    if (it == m_characters.end()) return;

    JPH::CharacterVirtual& character = *it->second.character;
    character.SetPosition(JPH::RVec3(position.x, position.y, position.z));
    character.SetLinearVelocity(JPH::Vec3::sZero());

    // Ground state from the new spot right away, without waiting for a move
    character.RefreshContacts(m_physicsSystem->GetDefaultBroadPhaseLayerFilter(it->second.layer),
                              m_physicsSystem->GetDefaultLayerFilter(it->second.layer), JPH::BodyFilter{},
                              JPH::ShapeFilter{}, *m_tempAllocator);
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IPhysics* CreatePhysics() { return new PhysicsModule(); }

extern "C" __declspec(dllexport) void DestroyPhysics(const IPhysics* physics) { delete physics; }