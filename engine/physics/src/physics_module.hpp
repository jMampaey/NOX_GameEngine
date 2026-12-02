#pragma once

#include "i_physics.hpp"
#include "jolt_config.hpp"

#include <deque>
#include <mutex>
#include <unordered_map>

// ── Object layers (Phase 29, Decision 6) ───────────────────────────────────
// Jolt object layers are the CollisionLayer values one to one (Auto is
// resolved before a body is created, so it never reaches Jolt).
//
// Which pairs collide is a CollisionMatrix (i_physics.hpp), set from the
// project settings (Physics triggers and a first attack, D4). The default:
//
//              World  Dynamic  Character  Enemy  Trigger
//   World        .       X         X        X       .
//   Dynamic      X       X         X        X       X
//   Character    X       X         X        X       X
//   Enemy        X       X         X        X       X
//   Trigger      .       X         X        X       .
//
// The filters below read the module's live matrix. Jolt calls them from its
// job threads during Update, so the matrix only changes between steps
// (SetCollisionMatrix, main thread).
namespace Layers {
    static constexpr JPH::uint COUNT = COLLISION_LAYER_COUNT;

    constexpr JPH::ObjectLayer ToJolt(const CollisionLayer layer) { return static_cast<JPH::ObjectLayer>(layer); }

    inline bool PairCollides(const CollisionMatrix& matrix, const JPH::ObjectLayer a, const JPH::ObjectLayer b) {
        return a < COUNT && b < COUNT && matrix.Collides(static_cast<CollisionLayer>(a), static_cast<CollisionLayer>(b));
    }
}

// Two broad-phase trees: one for things that never move (World), one for the
// rest. Keeping static geometry in its own tree means it is rarely rebuilt.
namespace BPLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING{0};
    static constexpr JPH::BroadPhaseLayer MOVING{1};
    static constexpr JPH::uint COUNT = 2;
}

// Jolt assumes the matrix is symmetric; SetCollisionMatrix keeps it so
static_assert(CollisionMatrix::Default().IsSymmetric(), "the default collision matrix must be symmetric");

// ── Collision filter implementations ──────────────────────────────────────
// Jolt requires concrete implementations of these three interfaces.
// They are small enough to live in the header.

class BPLayerInterface final : public JPH::BroadPhaseLayerInterface {
public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override { return BPLayers::COUNT; }

    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(const JPH::ObjectLayer layer) const override {
        return layer == Layers::ToJolt(CollisionLayer::World) ? BPLayers::NON_MOVING : BPLayers::MOVING;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == BPLayers::NON_MOVING ? "NonMoving" : "Moving";
    }
#endif
};

class ObjectVsBPLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    explicit ObjectVsBPLayerFilter(const CollisionMatrix* matrix) : m_matrix(matrix) {}

    [[nodiscard]] bool ShouldCollide(const JPH::ObjectLayer layer, const JPH::BroadPhaseLayer bp) const override {
        // The NON_MOVING tree only holds World. The MOVING tree holds every
        // other layer: always searched, the pair filter decides per object
        if (bp == BPLayers::NON_MOVING)
            return Layers::PairCollides(*m_matrix, layer, Layers::ToJolt(CollisionLayer::World));
        return true;
    }

private:
    const CollisionMatrix* m_matrix;
};

class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    explicit ObjectLayerPairFilter(const CollisionMatrix* matrix) : m_matrix(matrix) {}

    [[nodiscard]] bool ShouldCollide(const JPH::ObjectLayer a, const JPH::ObjectLayer b) const override {
        return Layers::PairCollides(*m_matrix, a, b);
    }

private:
    const CollisionMatrix* m_matrix;
};

// Query filter: only layers whose bit is in the mask
class LayerMaskFilter final : public JPH::ObjectLayerFilter {
public:
    explicit LayerMaskFilter(const LayerMask mask) : m_mask(mask) {}

    [[nodiscard]] bool ShouldCollide(const JPH::ObjectLayer layer) const override {
        return layer < Layers::COUNT && (m_mask & (1u << layer)) != 0;
    }

private:
    LayerMask m_mask;
};

// ── Character contacts ─────────────────────────────────────────────────────
// Characters push dynamic bodies but are never pushed by them (Phase 29): a
// box rolling into the player stops instead of shoving them. Jolt asks the
// listener for each body's velocity before solving a contact; reporting a
// dynamic body as standing still makes it act like a wall for the character,
// while the character still applies its impulse to it (mCanReceiveImpulses).
// OnAdjustBodyVelocity runs for every contact every update, unlike
// OnContactAdded, which Jolt 5.3+ only calls for new contacts.
class CharacterContactRules final : public JPH::CharacterContactListener {
public:
    void OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body& body, JPH::Vec3& linear,
                              JPH::Vec3& angular) override {
        if (body.GetMotionType() != JPH::EMotionType::Dynamic) return;
        linear  = JPH::Vec3::sZero();
        angular = JPH::Vec3::sZero();
    }
};

// ── Contact queue (Physics triggers and a first attack, D3) ─────────────────
// Jolt calls the listener from its worker threads during Update, several at
// once. The listener only counts contacts per body pair and queues a Begin
// when a pair goes from 0 to 1 sub-shape contacts and an End when it goes
// back to 0, under one mutex. The main thread drains the queue after the step
// (PhysicsModule::DrainContacts) and turns Jolt IDs into ours there.
//
// Sleep: when a body falls asleep, Jolt removes its contacts (OnContactRemoved
// with neither body active), and adds them again when it wakes. That is not
// the pair parting, so the pair is parked as asleep instead: no End, and the
// OnContactAdded on waking brings no new Begin. A parked pair whose bodies
// are awake again but that Jolt didn't re-add for two steps did part while
// asleep (e.g. teleported away): AfterStep queues its End then.
class ContactQueue final : public JPH::ContactListener {
public:
    struct Entry {
        ContactKind kind;
        JPH::BodyID a;
        JPH::BodyID b;
        JPH::Vec3   point;
        JPH::Vec3   normal;
        bool        sensorA = false;
        bool        sensorB = false;
    };

    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override;
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override;

    // Init: to ask whether a body is awake, from inside the callbacks
    void SetBodyInterface(const JPH::BodyInterface* noLock) { m_bodies = noLock; }

    // Main thread, right after each Update: parked pairs that woke up apart
    void AfterStep();

    // Main thread, between steps. The oldest entry, false if none.
    bool Pop(Entry* out);
    [[nodiscard]] uint32_t Size();

    // A destroyed body: its pairs and queued entries go, without an End
    void Forget(const JPH::BodyID& body);
    void Clear();

private:
    static uint64_t Key(const JPH::BodyID& a, const JPH::BodyID& b);

    struct Pair {
        JPH::BodyID a;
        JPH::BodyID b;
        uint32_t    contacts   = 0;     // sub-shape contacts touching now
        bool        sensorA    = false;
        bool        sensorB    = false;
        bool        asleep     = false; // parked: Jolt dropped the contacts because the bodies sleep
        uint32_t    awakeSteps = 0;     // parked, but a body is awake again: steps without a re-add
    };

    [[nodiscard]] bool IsAwake(const JPH::BodyID& body) const;

    std::mutex                         m_mutex;
    std::unordered_map<uint64_t, Pair> m_pairs; // every begun pair
    std::deque<Entry>                  m_queue;
    const JPH::BodyInterface*          m_bodies = nullptr;
};

// ── PhysicsModule ──────────────────────────────────────────────────────────

class PhysicsModule : public IPhysics {
public:
    // IModule
    void Shutdown() override;

    // IPhysics
    bool Init(const vec3& gravity) override;
    void Step(float dt) override;
    BodyID CreateBody(const BodyDesc& desc) override;
    void DestroyBody(BodyID id) override;
    void SetVelocity(BodyID id, const vec3& linear) override;
    void GetTransform(BodyID id, vec3* outPosition, vec3* outRotation) override;
    void SetTransform(BodyID id, const vec3& position, const vec3& eulerDegrees) override;
    void SetGravity(const vec3& gravity) override;
    uint32_t GetDebugBodies(DebugBodyInfo* outBuffer, uint32_t maxCount) override;
    void AddImpulse(BodyID id, const vec3& impulse) override;
    void SetCollisionMatrix(const CollisionMatrix& matrix) override;
    uint32_t DrainContacts(ContactEvent* outEvents, uint32_t maxEvents) override;
    [[nodiscard]] CollisionMatrix GetCollisionMatrix() const override { return m_collisionMatrix; }

    bool RayCast(const vec3& from, const vec3& dir, float maxDistance, LayerMask mask, RayHit* hit) override;
    bool SphereCast(const vec3& from, const vec3& dir, float maxDistance, float radius, LayerMask mask,
                    RayHit* hit) override;
    uint32_t SweepShape(const QueryShape& shape, const vec3& fromPosition, const vec3& fromRotation,
                        const vec3& toPosition, const vec3& toRotation, LayerMask mask, ShapeHit* outHits,
                        uint32_t maxHits) override;

    CharacterID CreateCharacter(const CharacterDesc& desc) override;
    void DestroyCharacter(CharacterID id) override;
    void MoveCharacter(CharacterID id, const vec3& velocity, float deltaTime) override;
    void GetCharacterState(CharacterID id, CharacterState* out) override;
    void SetCharacterPosition(CharacterID id, const vec3& position) override;

    // Most a single sweep turns per piece, and the most pieces (SweepShape)
    static constexpr float kSweepMaxPieceDegrees = 15.f;
    static constexpr int   kSweepMaxPieces       = 8;

private:
    // ── Jolt globals (initialized once per process) ────────────────────────
    // Jolt requires RegisterDefaultAllocator / Factory::CreateInstance to be
    // called exactly once — we guard with a flag so tests can construct
    // multiple PhysicsModules without double-initializing.
    static bool s_joltInitialised;

    // ── Per-instance Jolt objects ──────────────────────────────────────────
    JPH::TempAllocatorImpl* m_tempAllocator = nullptr;
    JPH::JobSystemThreadPool* m_jobSystem = nullptr;
    JPH::PhysicsSystem* m_physicsSystem = nullptr;

    // Declared before the filters, which keep a pointer to it
    CollisionMatrix m_collisionMatrix = CollisionMatrix::Default();

    BPLayerInterface m_bpLayerInterface;
    ObjectVsBPLayerFilter m_objVsBpFilter{&m_collisionMatrix};
    ObjectLayerPairFilter m_objLayerFilter{&m_collisionMatrix};

    // ── Body tracking ──────────────────────────────────────────────────────
    // Maps our BodyID (uint32_t) to Jolt's JPH::BodyID so we can look up
    // bodies by our own handle without leaking Jolt types across the boundary.
    // The reverse map turns a query hit back into our handle.
    uint32_t m_nextBodyID = 0;
    std::unordered_map<BodyID, JPH::BodyID> m_bodies;
    std::unordered_map<JPH::uint32, BodyID> m_bodyByJolt; // key: JPH::BodyID::GetIndexAndSequenceNumber()

    // ── Character tracking (Phase 29) ──────────────────────────────────────
    // Each character also owns a kinematic "inner body" on its layer, so
    // dynamic bodies and queries see it; Jolt moves it with the character and
    // removes it when the CharacterVirtual is destroyed.
    struct CharacterRecord {
        JPH::Ref<JPH::CharacterVirtual> character;
        CharacterDesc                   desc;
        JPH::ObjectLayer                layer = 0;
    };
    uint32_t m_nextCharacterID = 0;
    std::unordered_map<CharacterID, CharacterRecord> m_characters;
    CharacterContactRules m_characterContacts;

    // ── Contacts (D3) ──────────────────────────────────────────────────────
    ContactQueue m_contacts;

    // ── Helpers ────────────────────────────────────────────────────────────
    static JPH::Vec3 ToJPH(const vec3& v) { return {v.x, v.y, v.z}; }
    static vec3 FromJPH(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
    static JPH::Quat ToJoltRotation(const vec3& eulerDegrees);

    // Box / sphere / capsule from their sizes; null (with a message) if Jolt refuses them
    static JPH::RefConst<JPH::Shape> MakeShape(ShapeType type, const vec3& halfExtents, float radius,
                                               float halfHeight);

    BodyID ToNox(const JPH::BodyID& joltId) const;
    // The character whose inner body this is, or INVALID_CHARACTER
    CharacterID CharacterOfInnerBody(const JPH::BodyID& joltId) const;

    // Shared validation for both casts: normalises dir, false if the query
    // can't hit anything
    bool PrepareQuery(const vec3& dir, float maxDistance, LayerMask mask, JPH::Vec3& outDir) const;
};