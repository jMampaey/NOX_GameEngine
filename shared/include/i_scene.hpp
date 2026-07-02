#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IScene : IModule {
    // Entities
    virtual entityID CreateEntity(const char* name) = 0;
    virtual void DestroyEntity(entityID entity) = 0;

    // Hierarchy
    virtual void SetParent(entityID child, entityID parent) = 0;
    virtual void GetChildren(entityID id, entityID* out_buffer, uint32_t* out_count) = 0;

    // Transforms
    virtual void GetWorldTransform(entityID id, mat4* out_transform) = 0;
    virtual void SetLocalPosition(entityID id, const vec3& position) = 0;
    virtual void SetLocalRotation(entityID id, const vec3& euler_degrees) = 0;
    virtual void SetLocalScale(entityID id, const vec3& scale) = 0;
};