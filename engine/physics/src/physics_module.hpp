#pragma once

#include "i_physics.hpp"
#include "jolt_config.hpp"

#include <unordered_map>

// ── Object layers (Phase 29, Decision 6) ───────────────────────────────────
// Jolt object layers are the CollisionLayer values one to one (Auto is
// resolved before a body is created, so it never reaches Jolt).
//
// Collision matrix — symmetric, X = the pair collides:
//
//              World  Dynamic  Character  Enemy  Trigger
//   World        .       X         X        X       .
//   Dynamic      X       X         X        X       X
//   Character    X       X         X        X       X
//   Enemy        X       X         X        X       X
//   Trigger      .       X         X        X       .
//
// World vs World: static geometry never needs contacts. Trigger only overlaps
// moving things (triggers themselves come with the backlog item).
namespace Layers {
    static constexpr JPH::uint COUNT = COLLISION_LAYER_COUNT;

    constexpr JPH::ObjectLayer ToJolt(const CollisionLayer layer) { return static_cast<JPH::ObjectLayer>(layer); }

    // Row of the matrix above as a LayerMask
    constexpr LayerMask CollidesWith(const JPH::ObjectLayer layer) {
        constexpr LayerMask moving = LayerBit(CollisionLayer::Dynamic) | LayerBit(CollisionLayer::Character) |
                                     LayerBit(CollisionLayer::Enemy);
        switch (static_cast<CollisionLayer>(layer)) {
            case CollisionLayer::World:
            case CollisionLayer::Trigger:   return moving;
            case CollisionLayer::Dynamic:
            case CollisionLayer::Character:
            case CollisionLayer::Enemy:     return LAYER_MASK_ALL;
            default:                        return 0;
        }
    }

    constexpr bool PairCollides(const JPH::ObjectLayer a, const JPH::ObjectLayer b) {
        return b < COUNT && (CollidesWith(a) & (1u << b)) != 0;
    }
}

// Two broad-phase trees: one for things that never move (World), one for the
// rest. Keeping static geometry in its own tree means it is rarely rebuilt.
namespace BPLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING{0};
    static constexpr JPH::BroadPhaseLayer MOVING{1};
    static constexpr JPH::uint COUNT = 2;
}

// Compile-time check that the matrix is symmetric — Jolt assumes it is
constexpr bool LayerMatrixIsSymmetric() {
    for (JPH::ObjectLayer a = 0; a < Layers::COUNT; ++a)
        for (JPH::ObjectLayer b = 0; b < Layers::COUNT; ++b)
            if (Layers::PairCollides(a, b) != Layers::PairCollides(b, a)) return false;
    return true;
}
static_assert(LayerMatrixIsSymmetric(), "collision matrix must be symmetric");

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
    [[nodiscard]] bool ShouldCollide(const JPH::ObjectLayer layer, const JPH::BroadPhaseLayer bp) const override {
        // The NON_MOVING tree only holds World; the MOVING tree holds every
        // other layer, and every layer collides with at least one of those
        if (bp == BPLayers::NON_MOVING) return Layers::PairCollides(layer, Layers::ToJolt(CollisionLayer::World));
        return true;
    }
};

class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    [[nodiscard]] bool ShouldCollide(const JPH::ObjectLayer a, const JPH::ObjectLayer b) const override {
        return a < Layers::COUNT && Layers::PairCollides(a, b);
    }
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

    BPLayerInterface m_bpLayerInterface;
    ObjectVsBPLayerFilter m_objVsBpFilter;
    ObjectLayerPairFilter m_objLayerFilter;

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