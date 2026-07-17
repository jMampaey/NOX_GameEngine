#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IScene : IModule {
    virtual bool Init() = 0;
    // Entities
    virtual EntityID CreateEntity(const char* name) = 0;
    virtual void DestroyEntity(EntityID entity) = 0;

    // Hierarchy
    virtual void SetParent(EntityID child, EntityID parent) = 0;
    virtual void GetChildren(EntityID id, EntityID* outBuffer, uint32_t capacity, uint32_t* outCount) = 0;
    virtual void SetSiblingOrder(EntityID id, uint32_t order) = 0;

    // Transforms
    virtual void GetLocalTransform(EntityID id, vec3* outPosition, vec3* outRotation, vec3* outScale) = 0;
    virtual void GetWorldTransform(EntityID id, mat4* outTransform) = 0;
    virtual void SetLocalPosition(EntityID id, const vec3& position) = 0;
    virtual void SetLocalRotation(EntityID id, const vec3& eulerDegrees) = 0;
    virtual void SetLocalScale(EntityID id, const vec3& scale) = 0;

    virtual void GetEntityName(EntityID id, char* outBuffer, uint32_t bufferSize) = 0;
    virtual uint32_t GetRootEntities(EntityID* outBuffer, uint32_t maxCount) = 0;

    // Materials
    // Assign a material asset handle and an optional per-entity tint override
    // to an entity. tintOverride=0xFFFFFFFF means no override (full white).
    // Passing INVALID_MATERIAL removes any existing MaterialComponent.
    virtual void SetMaterial(EntityID id, MaterialHandle handle, uint32_t tintOverride = 0xFFFFFFFF) = 0;

    // Retrieve the material handle and tint override for an entity.
    // Outputs INVALID_MATERIAL / 0xFFFFFFFF if the entity has no MaterialComponent.
    // Either out-pointer may be null if the caller doesn't need that value.
    virtual void GetMaterial(EntityID id, MaterialHandle* outHandle, uint32_t* outTint) = 0;
};