#pragma once

#include "i_module.hpp"
#include "types.hpp"
#include "entity_uuid.hpp"
#include "reflection.hpp"

class ComponentRegistry;

// ── IScene ─────────────────────────────────────────────────────────────────
// The entity hierarchy and its components. All arguments are PODs or raw
// pointer + size pairs, so the interface is safe across the DLL boundary.
// Components that reference assets store AssetIDs, never runtime handles
// (Phase 14, Decision 2) — handles are looked up when drawing.

struct IScene : IModule {
    virtual bool Init() = 0;
    // Entities
    virtual EntityID CreateEntity(const char* name) = 0;
    virtual void DestroyEntity(EntityID entity) = 0;

    // Destroys every entity. CreateEntity keeps working afterwards; old
    // EntityIDs become invalid (IDs may be recycled with a new version).
    virtual void Clear() = 0;

    // Rename an entity. A null name is ignored; longer names are truncated to
    // 63 characters.
    virtual void SetEntityName(EntityID id, const char* name) = 0;

    // Every entity, in unspecified order. Writes up to maxCount IDs and returns
    // how many were written; with a null outBuffer, returns the total number of
    // entities (maxCount is then ignored) — call once to size the buffer.
    virtual uint32_t GetAllEntities(EntityID* outBuffer, uint32_t maxCount) = 0;

    // An entity with this exact name, or INVALID_ENTITY. Names are not unique:
    // with duplicates, which one is returned is unspecified.
    virtual EntityID FindEntityByName(const char* name) = 0;

    // Hierarchy
    virtual void SetParent(EntityID child, EntityID parent) = 0;
    virtual void GetChildren(EntityID id, EntityID* outBuffer, uint32_t capacity, uint32_t* outCount) = 0;
    virtual void SetSiblingOrder(EntityID id, uint32_t order) = 0;

    // The entity's parent, or INVALID_ENTITY for a root or an unknown entity
    virtual EntityID GetParent(EntityID id) = 0;

    // Transforms
    virtual void GetLocalTransform(EntityID id, vec3* outPosition, vec3* outRotation, vec3* outScale) = 0;
    virtual void GetWorldTransform(EntityID id, mat4* outTransform) = 0;
    virtual void SetLocalPosition(EntityID id, const vec3& position) = 0;
    virtual void SetLocalRotation(EntityID id, const vec3& eulerDegrees) = 0;
    virtual void SetLocalScale(EntityID id, const vec3& scale) = 0;

    virtual void GetEntityName(EntityID id, char* outBuffer, uint32_t bufferSize) = 0;
    virtual uint32_t GetRootEntities(EntityID* outBuffer, uint32_t maxCount) = 0;

    // Materials
    // Assign a material ASSET (.noxmat, Phase 19) and an optional per-entity
    // tint override. tintOverride=0xFFFFFFFF means no override (full white).
    // Passing INVALID_ASSET removes the MaterialComponent, like SetMesh. The
    // ID doesn't have to be loaded — an unloaded material draws white.
    virtual void SetMaterial(EntityID id, AssetID material, uint32_t tintOverride = 0xFFFFFFFF) = 0;

    // The material asset and tint override of an entity. Outputs
    // INVALID_ASSET / 0xFFFFFFFF if the entity has no MaterialComponent.
    // Either out-pointer may be null if the caller doesn't need that value.
    virtual void GetMaterial(EntityID id, AssetID* outMaterial, uint32_t* outTint) = 0;

    // Meshes
    // Assign the mesh ASSET an entity draws. INVALID_ASSET removes the
    // MeshComponent. The ID doesn't have to be loaded (or even exist) — an
    // unresolved mesh simply isn't drawn.
    virtual void SetMesh(EntityID id, AssetID mesh) = 0;

    // False (and *outMesh untouched) if the entity has no MeshComponent.
    // outMesh may be null to only test for the component.
    virtual bool GetMesh(EntityID id, AssetID* outMesh) = 0;

    // Rigidbodies
    // Store the entity's rigidbody settings; nullptr removes the component.
    // Bodies are created from these settings in Play mode (PhysicsSync).
    virtual void SetRigidBody(EntityID id, const RigidBodyDesc* desc) = 0;

    // False (and *outDesc untouched) if the entity has no RigidBodyComponent.
    // outDesc may be null to only test for the component.
    virtual bool GetRigidBody(EntityID id, RigidBodyDesc* outDesc) = 0;

    // Cameras
    // Store the entity's camera settings; nullptr removes the CameraComponent.
    // The camera views the scene from the entity's world transform.
    virtual void SetCamera(EntityID id, const CameraDesc* desc) = 0;

    // False (and *outDesc untouched) if the entity has no CameraComponent.
    // outDesc may be null to only test for the component.
    virtual bool GetCamera(EntityID id, CameraDesc* outDesc) = 0;

    // The camera the game is seen through: the entity with a primary camera and
    // the lowest EntityID, or INVALID_ENTITY if there is none. outPrimaryCount
    // (optional) receives how many primary cameras exist, so the editor can
    // warn when more than one does.
    virtual EntityID GetPrimaryCamera(uint32_t* outPrimaryCount = nullptr) = 0;

    // Debug showcase
    // A marker: game.dll draws its debug-draw demo only in a scene that has an
    // entity with it, centred on that entity. true adds the marker, false removes it.
    virtual void SetDebugShowcase(EntityID id, bool enabled) = 0;
    virtual bool HasDebugShowcase(EntityID id) = 0;

    // The showcase entity (lowest EntityID if several), or INVALID_ENTITY
    virtual EntityID FindDebugShowcase() = 0;

    // ── Generic components (Phase 17, Step 3) ──────────────────────────────
    // Reflected components stored by type ID in type-erased pools owned by the
    // scene. game.dll components live here. The engine's own components
    // (transform, mesh, …) still use the typed calls above until they are
    // migrated in Step 5.
    //
    // A pool remembers each type's size and alignment, never a pointer into
    // the DLL that declared it, so the data survives a game.dll hot reload as
    // plain bytes (components are trivially copyable). After a reload,
    // DropMismatchedComponentTypes (component_layout.hpp) removes types whose
    // layout changed.
    //
    // Pointers returned by AddComponent / GetComponentData stay valid until
    // the next AddComponent or RemoveComponent of the SAME type (the pool may
    // grow or move its last element), or until the entity is destroyed.
    // Main thread only.

    // Adds the component with its default value (info.construct) and returns
    // its data. If the entity already has it, returns the existing data
    // unchanged. nullptr for an invalid entity, an invalid info, an alignment
    // above 16, or a size/alignment that differs from the existing pool.
    virtual void* AddComponent(EntityID id, const ComponentInfo& info) = 0;

    // False if the entity didn't have it
    virtual bool RemoveComponent(EntityID id, ComponentTypeID type) = 0;

    virtual bool HasComponent(EntityID id, ComponentTypeID type) = 0;

    // The component's data, or nullptr if the entity doesn't have it — or if
    // expectedSize isn't the pool's size (a stale type after a reload).
    virtual void* GetComponentData(EntityID id, ComponentTypeID type, uint32_t expectedSize) = 0;

    // The generic components on an entity, in the order their pools were
    // created. Same buffer convention as GetAllEntities.
    virtual uint32_t GetComponentTypes(EntityID id, ComponentTypeID* outBuffer, uint32_t maxCount) = 0;

    // Every entity with this component, in unspecified order. Same buffer
    // convention as GetAllEntities.
    virtual uint32_t GetEntitiesWith(ComponentTypeID type, EntityID* outBuffer, uint32_t maxCount) = 0;

    // Size and alignment of the type's pool. False if no pool exists for it.
    // Either out-pointer may be null.
    virtual bool GetComponentLayout(ComponentTypeID type, uint32_t* outSize, uint32_t* outAlignment) = 0;

    // Removes the component from every entity and forgets the pool's layout.
    // Returns how many instances were removed.
    virtual uint32_t RemoveComponentType(ComponentTypeID type) = 0;

    // ── Component registry & unresolved components (Phase 17, Step 4a) ─────
    // The registry that describes the scene's generic components. The scene
    // only stores the pointer (it never calls into it); SceneSerializer uses
    // it to read and write components by field name. nullptr is allowed: the
    // serializer then keeps every component it loads as unresolved.
    virtual void SetComponentRegistry(const ComponentRegistry* registry) = 0;

    // Registers the engine's own components (nox.Transform, …; declared in
    // engine.scene, Phase 17 Step 5) into `registry` as ComponentOwner::Engine.
    // Call once at startup, before loading a scene or game.dll. Their
    // descriptions live in engine.scene.dll, so the scene module must outlive
    // the registration. Returns how many were registered.
    virtual uint32_t RegisterComponents(ComponentRegistry& registry) = 0;
    virtual const ComponentRegistry* GetComponentRegistry() = 0;

    // A component loaded from a file whose type isn't registered (game.dll not
    // loaded, or the component was removed from the code). Kept as raw JSON
    // so saving writes it back unchanged instead of losing it. json == nullptr
    // removes it. Replaces an existing entry with the same name.
    virtual void SetUnresolvedComponent(EntityID id, const char* name, const char* json) = 0;
    virtual uint32_t GetUnresolvedComponentCount(EntityID id) = 0;

    // Name and JSON of the index-th unresolved component. The pointers stay
    // valid until the entity's unresolved components change. False for an
    // index out of range (outputs untouched).
    virtual bool GetUnresolvedComponent(EntityID id, uint32_t index, const char** outName, const char** outJson) = 0;

    // ── Entity UUIDs (Phase 20, Step 1) ────────────────────────────────────
    // Every entity has a UUID (entity_uuid.hpp), generated by CreateEntity and
    // unique within the scene. It survives save → load, Play → Stop and an
    // undo that recreates a deleted entity; the EntityID does not.

    // The entity's UUID, or INVALID_ENTITY_UUID for an unknown entity
    virtual EntityUUID GetEntityUUID(EntityID id) = 0;

    // The entity with this UUID, or INVALID_ENTITY
    virtual EntityID FindEntityByUUID(const EntityUUID& uuid) = 0;

    // Replaces the entity's UUID — used by the serializer to give a loaded
    // entity its saved UUID. False (nothing changed) for an unknown entity,
    // INVALID_ENTITY_UUID, or a UUID another entity already has. Setting an
    // entity's own UUID again is a no-op that returns true.
    virtual bool SetEntityUUID(EntityID id, const EntityUUID& uuid) = 0;

    // ── Typed wrappers for gameplay code ───────────────────────────────────
    // T must be declared with NOX_COMPONENT. The ID is computed at compile
    // time and sizeof(T) is checked, so a stale layout reads as "absent".
    //
    //     if (auto* hp = scene->Get<Health>(entity)) hp->current -= damage;

    template <typename T>
    T* Add(const EntityID id) {
        reflection_detail::CheckComponentType<T>();
        ComponentInfo info;
        info.name      = ComponentName<T>();
        info.id        = ComponentID<T>();
        info.size      = static_cast<uint32_t>(sizeof(T));
        info.alignment = static_cast<uint32_t>(alignof(T));
        info.construct = &reflection_detail::Construct<T>;
        return static_cast<T*>(AddComponent(id, info));
    }

    template <typename T>
    T* Get(const EntityID id) {
        return static_cast<T*>(GetComponentData(id, ComponentID<T>(), static_cast<uint32_t>(sizeof(T))));
    }

    template <typename T>
    bool Has(const EntityID id) { return Get<T>(id) != nullptr; }

    template <typename T>
    bool Remove(const EntityID id) { return RemoveComponent(id, ComponentID<T>()); }
};