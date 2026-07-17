#pragma once

#include "i_scene.hpp"
#include <types.hpp>
#include "ecs/registry.hpp"

// Component stored on every scene entity
struct TransformComponent {
    vec3 position = {0.0f, 0.0f, 0.0f};
    vec3 rotation = {0.0f, 0.0f, 0.0f}; // Euler degrees
    vec3 scale = {1.0f, 1.0f, 1.0f};
};

// Per-entity material assignment.
// handle       — index into MaterialRegistry; INVALID_MATERIAL = use engine default.
// tintOverride — RGBA8 packed multiplier applied on top of the asset's base tint.
//                0xFFFFFFFF (white) = no override, asset tint is used as-is.
struct MaterialComponent {
    MaterialHandle handle       = INVALID_MATERIAL;
    uint32_t       tintOverride = 0xFFFFFFFF;
};

// Stores name and hierarchy info - not exposes across the boundary
struct SceneNodeComponent {
    char name[64] = {};
    EntityID parent = INVALID_ENTITY;
    uint32_t order = 0; // Position among siblings
};

class SceneManager : public IScene {
public:
    // IModule
    bool Init() override { return true; }
    void Shutdown() override { m_registry.Raw().clear(); }

    // IScene
    EntityID CreateEntity(const char* entityName) override;

    void DestroyEntity(EntityID entity) override;

    void SetParent(EntityID child, EntityID parent) override;

    void GetChildren(EntityID entity, EntityID* outBuffer, uint32_t capacity, uint32_t* outCount) override;
    void SetSiblingOrder(EntityID entity, uint32_t order) override;

    void GetLocalTransform(EntityID entity, vec3* outPosition, vec3* outRotation, vec3* outScale) override;
    void GetWorldTransform(EntityID entity, mat4* outTransform) override;

    void SetLocalPosition(EntityID entity, const vec3& position) override;

    void SetLocalRotation(EntityID entity, const vec3& rotation) override;

    void SetLocalScale(EntityID entity, const vec3& scale) override;

    void GetEntityName(EntityID entity, char* outBuffer, uint32_t bufferSize) override;

    uint32_t GetRootEntities(EntityID* outBuffer, uint32_t maxCount) override;

    void SetMaterial(EntityID entity, MaterialHandle handle, uint32_t tintOverride = 0xFFFFFFFF) override;
    void GetMaterial(EntityID entity, MaterialHandle* outHandle, uint32_t* outTint) override;

private:
    Registry m_registry;

    mat4 LocalTransform(EntityID entity);
    uint32_t GetSiblingCount(EntityID parent);
};