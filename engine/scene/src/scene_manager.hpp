#pragma once

#include "i_scene.hpp"
#include <types.hpp>
#include "ecs/registry.hpp"
#include "component_registry.hpp"

#include <string>
#include <unordered_map>
#include <vector>

// Engine components: one header each in components/ (Phase 17). Included
// here because the typed IScene calls below read them.
#include "native_component.hpp"
#include "components/transform.hpp"
#include "components/mesh.hpp"
#include "components/material.hpp"
#include "components/rigidbody.hpp"
#include "components/camera.hpp"
#include "components/debug_showcase.hpp"

// Stores name and hierarchy info - not exposes across the boundary
struct SceneNodeComponent {
    char name[64] = {};
    EntityID parent = INVALID_ENTITY;
    uint32_t order = 0; // Position among siblings
};

// The entity's permanent identity (Phase 20). A separate EnTT component, not
// a field of SceneNodeComponent, so the structured bindings on that struct
// stay as they are.
struct EntityUUIDComponent {
    EntityUUID uuid;
};

class SceneManager : public IScene {
public:
    // IModule
    // Fills the scene's own registry with the engine components, so every
    // SceneManager — Init or not — can save and load (Step 5c)
    SceneManager();

    bool Init() override { return true; }
    void Shutdown() override;

    // IScene
    EntityID CreateEntity(const char* entityName) override;

    void DestroyEntity(EntityID entity) override;

    void SetParent(EntityID child, EntityID parent) override;

    void GetChildren(EntityID entity, EntityID* outBuffer, uint32_t capacity, uint32_t* outCount) override;
    void SetSiblingOrder(EntityID entity, uint32_t order) override;
    EntityID GetParent(EntityID entity) override;

    void GetLocalTransform(EntityID entity, vec3* outPosition, vec3* outRotation, vec3* outScale) override;
    void GetWorldTransform(EntityID entity, mat4* outTransform) override;

    void SetLocalPosition(EntityID entity, const vec3& position) override;

    void SetLocalRotation(EntityID entity, const vec3& rotation) override;

    void SetLocalScale(EntityID entity, const vec3& scale) override;

    void GetEntityName(EntityID entity, char* outBuffer, uint32_t bufferSize) override;

    uint32_t GetRootEntities(EntityID* outBuffer, uint32_t maxCount) override;

    void SetMaterial(EntityID entity, AssetID material, uint32_t tintOverride = 0xFFFFFFFF) override;
    void GetMaterial(EntityID entity, AssetID* outMaterial, uint32_t* outTint) override;

    void Clear() override;
    void SetEntityName(EntityID entity, const char* name) override;
    uint32_t GetAllEntities(EntityID* outBuffer, uint32_t maxCount) override;
    EntityID FindEntityByName(const char* name) override;

    void SetMesh(EntityID entity, AssetID mesh) override;
    bool GetMesh(EntityID entity, AssetID* outMesh) override;

    void SetRigidBody(EntityID entity, const RigidBodyDesc* desc) override;
    bool GetRigidBody(EntityID entity, RigidBodyDesc* outDesc) override;

    void SetCamera(EntityID entity, const CameraDesc* desc) override;
    bool GetCamera(EntityID entity, CameraDesc* outDesc) override;
    EntityID GetPrimaryCamera(uint32_t* outPrimaryCount = nullptr) override;

    void SetDebugShowcase(EntityID entity, bool enabled) override;
    bool HasDebugShowcase(EntityID entity) override;
    EntityID FindDebugShowcase() override;

    void* AddComponent(EntityID entity, const ComponentInfo& info) override;
    bool RemoveComponent(EntityID entity, ComponentTypeID type) override;
    bool HasComponent(EntityID entity, ComponentTypeID type) override;
    void* GetComponentData(EntityID entity, ComponentTypeID type, uint32_t expectedSize) override;
    uint32_t GetComponentTypes(EntityID entity, ComponentTypeID* outBuffer, uint32_t maxCount) override;
    uint32_t GetEntitiesWith(ComponentTypeID type, EntityID* outBuffer, uint32_t maxCount) override;
    bool GetComponentLayout(ComponentTypeID type, uint32_t* outSize, uint32_t* outAlignment) override;
    uint32_t RemoveComponentType(ComponentTypeID type) override;

    void SetComponentRegistry(const ComponentRegistry* registry) override { m_componentRegistry = registry; }

    // The registry set with SetComponentRegistry (the editor's: engine + game
    // components), or else the scene's own, holding the engine components
    // only — so a bare scene can still be saved and loaded (Step 5c)
    const ComponentRegistry* GetComponentRegistry() override {
        return m_componentRegistry ? m_componentRegistry : &m_engineComponents;
    }
    uint32_t RegisterComponents(ComponentRegistry& registry) override;

    void SetUnresolvedComponent(EntityID entity, const char* name, const char* json) override;
    uint32_t GetUnresolvedComponentCount(EntityID entity) override;
    bool GetUnresolvedComponent(EntityID entity, uint32_t index, const char** outName, const char** outJson) override;

    EntityUUID GetEntityUUID(EntityID entity) override;
    EntityID FindEntityByUUID(const EntityUUID& uuid) override;
    bool SetEntityUUID(EntityID entity, const EntityUUID& uuid) override;

private:
    Registry m_registry;

    // One dense pool per generic component type (Phase 17, Step 3). Holds the
    // type's layout and a copy of its name — never a pointer into the DLL
    // that declared it, so the pool outlives a game.dll reload.
    // Instances are packed: instance i lives at data[i * size]; entities[i]
    // owns it. Removal swaps the last instance into the gap.
    struct ComponentPool {
        ComponentTypeID                        id        = INVALID_COMPONENT_TYPE;
        uint32_t                               size      = 0;
        uint32_t                               alignment = 0;
        char                                   name[64]  = {};
        std::vector<unsigned char>             data;
        std::vector<EntityID>                  entities;
        std::unordered_map<EntityID, uint32_t> index;
    };

    // Creation order, which GetComponentTypes reports
    std::vector<ComponentPool> m_pools;

    const ComponentRegistry* m_componentRegistry = nullptr;
    ComponentRegistry        m_engineComponents;  // filled by Init

    struct UnresolvedComponent {
        std::string name;
        std::string json;
    };
    std::unordered_map<EntityID, std::vector<UnresolvedComponent>> m_unresolved;

    // UUID → entity, kept in step with every EntityUUIDComponent
    std::unordered_map<EntityUUID, EntityID, EntityUUIDHash> m_uuidToEntity;

    ComponentPool* FindPool(ComponentTypeID type);
    static const NativeComponent* FindNative(ComponentTypeID type);
    static void RemoveFromPool(ComponentPool& pool, EntityID entity);
    void RemoveAllGenericComponents(EntityID entity);
    void ClearPools();

    // The children of `parent` (INVALID_ENTITY: the roots) in sibling order:
    // the first `capacity` into `outBuffer` (if not null). Returns the total.
    uint32_t ChildrenInOrder(EntityID parent, EntityID* outBuffer, uint32_t capacity);

    mat4 LocalTransform(EntityID entity);
    uint32_t GetSiblingCount(EntityID parent);
};