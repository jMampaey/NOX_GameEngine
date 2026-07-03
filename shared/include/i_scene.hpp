#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IScene : IModule {
    // Entities
    virtual EntityID CreateEntity(const char* name) = 0;
    virtual void DestroyEntity(EntityID entity) = 0;

    // Hierarchy
    virtual void SetParent(EntityID child, EntityID parent) = 0;
    virtual void GetChildren(EntityID id, EntityID* out_buffer, uint32_t* out_count) = 0;

    // Transforms
    virtual void GetWorldTransform(EntityID id, mat4* out_transform) = 0;
    virtual void SetLocalPosition(EntityID id, const vec3& position) = 0;
    virtual void SetLocalRotation(EntityID id, const vec3& euler_degrees) = 0;
    virtual void SetLocalScale(EntityID id, const vec3& scale) = 0;
};