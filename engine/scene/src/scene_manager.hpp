#pragma once

#include "i_scene.hpp"
#include <types.hpp>
#include "ecs/registry.hpp"
#include "component_registry.hpp"

#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Component stored on every scene entity
// ── Native components (Phase 17, Step 5, Decision A) ───────────────────────
// Engine components stay in EnTT storage (the typed calls below read them
// every frame). This table lets the generic IScene calls reach them too:
// GetComponentData returns a pointer straight into EnTT's storage, so the
// reflected struct IS the EnTT component. Defined in engine_components.cpp,
// next to the components' NOX_COMPONENT declarations. Table order is the
// order GetComponentTypes reports them in (before the pools).
struct NativeComponent {
    ComponentTypeID id        = INVALID_COMPONENT_TYPE;
    uint32_t        size      = 0;
    uint32_t        alignment = 0;
    void*    (*get)(Registry& registry, EntityID entity)    = nullptr; // nullptr if absent
    void     (*add)(Registry& registry, EntityID entity)    = nullptr; // default value; no-op if present
    bool     (*remove)(Registry& registry, EntityID entity) = nullptr; // false if absent or required
    uint32_t (*list)(Registry& registry, EntityID* outBuffer, uint32_t maxCount) = nullptr;
};

std::span<const NativeComponent> NativeComponents();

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

// The mesh asset an entity draws. An AssetID, not a MeshHandle: handles
// change on every hot reload, the asset's identity never does.
struct MeshComponent {
    AssetID mesh = INVALID_ASSET;
};

// Authored rigidbody settings — the body itself only exists in Play mode.
// The EnTT component IS the RigidBodyDesc (Phase 17, Step 5b), like the camera.
using RigidBodyComponent = RigidBodyDesc;

// Authored camera settings — the view comes from the entity's world transform.
// The EnTT component IS the CameraDesc (Phase 17, Step 5b): reflection lists
// fields by member pointer, which can't reach into a nested `desc` member.
using CameraComponent = CameraDesc;

// Marks the entity game.dll centres its debug-draw demo on. Not an empty
// struct: the registry's AddComponent returns a reference, which EnTT doesn't
// provide for empty (tag) types
struct DebugShowcaseComponent {
    bool enabled = true;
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

    void SetMaterial(EntityID entity, MaterialHandle handle, uint32_t tintOverride = 0xFFFFFFFF) override;
    void GetMaterial(EntityID entity, MaterialHandle* outHandle, uint32_t* outTint) override;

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

    ComponentPool* FindPool(ComponentTypeID type);
    static const NativeComponent* FindNative(ComponentTypeID type);
    static void RemoveFromPool(ComponentPool& pool, EntityID entity);
    void RemoveAllGenericComponents(EntityID entity);
    void ClearPools();

    mat4 LocalTransform(EntityID entity);
    uint32_t GetSiblingCount(EntityID parent);
};