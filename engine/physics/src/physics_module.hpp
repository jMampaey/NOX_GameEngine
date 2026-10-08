#pragma once

#include "i_physics.hpp"
#include "jolt_config.hpp"

#include <unordered_map>

// ── Layer IDs ──────────────────────────────────────────────────────────────
// Jolt uses object layers and broad phase layers to filter collision pairs.
// For Phase 8 we only need two layers: static geometry and dynamic bodies.
namespace Layers {
    static constexpr JPH::ObjectLayer STATIC = 0;
    static constexpr JPH::ObjectLayer DYNAMIC = 1;
    static constexpr JPH::uint COUNT = 2;
}

namespace BPLayers {
    static constexpr JPH::BroadPhaseLayer STATIC{0};
    static constexpr JPH::BroadPhaseLayer DYNAMIC{1};
    static constexpr JPH::uint COUNT = 2;
}

// ── Collision filter implementations ──────────────────────────────────────
// Jolt requires concrete implementations of these three interfaces.
// They are small enough to live in the header.

class BPLayerInterface final : public JPH::BroadPhaseLayerInterface {
public:
    [[nodiscard]] JPH::uint GetNumBroadPhaseLayers() const override { return BPLayers::COUNT; }

    [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == Layers::STATIC ? BPLayers::STATIC : BPLayers::DYNAMIC;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
        return layer == BPLayers::STATIC ? "Static" : "Dynamic";
    }
#endif
};

class ObjectVsBPLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer bp) const override {
        if (layer == Layers::STATIC) return bp == BPLayers::DYNAMIC;
        if (layer == Layers::DYNAMIC) return true;
        return false;
    }
};

class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        if (a == Layers::STATIC) return b == Layers::DYNAMIC;
        if (a == Layers::DYNAMIC) return true;
        return false;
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
    // bodies by our own handle without leaking Jolt types across the boundary
    uint32_t m_nextBodyID = 0;
    std::unordered_map<BodyID, JPH::BodyID> m_bodies;

    // ── Helpers ────────────────────────────────────────────────────────────
    static JPH::Vec3 ToJPH(const vec3& v) { return {v.x, v.y, v.z}; }
    static vec3 FromJPH(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
};