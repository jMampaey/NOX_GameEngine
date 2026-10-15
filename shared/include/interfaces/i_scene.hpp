#pragma once

#include "i_module.hpp"
#include "types.hpp"
#include "entity_uuid.hpp"
#include "reflection.hpp"

/// @file
/// Scene module interface (engine.scene): entities, hierarchy and components.

class ComponentRegistry;

/// The entity hierarchy and its components.
///
/// Implemented by engine.scene on top of EnTT. All arguments are PODs or raw
/// pointer + size pairs, so the interface is safe across the DLL boundary.
/// Components that reference assets store AssetIDs, never runtime handles;
/// the handles are looked up when drawing.
///
/// **Buffer convention.** Calls that return a list of IDs take an output
/// buffer and its capacity. They write up to `maxCount` entries and return
/// how many were written. With a null buffer they return the total count
/// instead (`maxCount` is then ignored), so you can call once to size the buffer:
/// @code
/// const uint32_t count = scene->GetAllEntities(nullptr, 0);
/// std::vector<EntityID> entities(count);
/// scene->GetAllEntities(entities.data(), count);
/// @endcode
struct IScene : IModule {
    /// Initialises the module.
    /// @return False if initialisation failed.
    virtual bool Init() = 0;

    /// @name Entities
    /// @{

    /// Creates an entity with a transform and a new UUID.
    /// @param name Display name; truncated to 63 characters.
    /// @return The new entity.
    virtual EntityID CreateEntity(const char* name) = 0;

    /// Destroys an entity and all of its components.
    /// @param entity Entity to destroy.
    virtual void DestroyEntity(EntityID entity) = 0;

    /// Destroys every entity.
    ///
    /// CreateEntity() keeps working afterwards. Old EntityIDs become invalid;
    /// IDs may be recycled with a new version.
    virtual void Clear() = 0;

    /// Renames an entity.
    /// @param id   Entity to rename.
    /// @param name New name. Null is ignored; longer names are truncated to 63 characters.
    virtual void SetEntityName(EntityID id, const char* name) = 0;

    /// Lists every entity, in unspecified order. Uses the buffer convention.
    /// @param[out] outBuffer Receives the IDs, or null to only count.
    /// @param maxCount       Capacity of @p outBuffer.
    /// @return Number of IDs written, or the total number of entities if @p outBuffer is null.
    virtual uint32_t GetAllEntities(EntityID* outBuffer, uint32_t maxCount) = 0;

    /// Finds an entity by exact name.
    ///
    /// Names are not unique: with duplicates, which one is returned is unspecified.
    /// @param name Name to search for.
    /// @return A matching entity, or INVALID_ENTITY.
    virtual EntityID FindEntityByName(const char* name) = 0;

    /// @}

    /// @name Hierarchy
    /// @{

    /// Moves an entity under a new parent.
    /// @param child  Entity to move.
    /// @param parent New parent, or INVALID_ENTITY to make @p child a root.
    virtual void SetParent(EntityID child, EntityID parent) = 0;

    /// Lists the direct children of an entity, in sibling order.
    ///
    /// Writes the first @p capacity children in sibling order; @p outCount
    /// always receives the total number of children, so a call with a null
    /// buffer sizes it.
    /// @param id             Parent entity.
    /// @param[out] outBuffer Receives the child IDs, or null to only count.
    /// @param capacity       Capacity of @p outBuffer.
    /// @param[out] outCount  Receives the total number of children; may be null.
    virtual void GetChildren(EntityID id, EntityID* outBuffer, uint32_t capacity, uint32_t* outCount) = 0;

    /// Moves an entity to a position among its siblings.
    /// @param id    Entity to reorder.
    /// @param order New index among its siblings.
    virtual void SetSiblingOrder(EntityID id, uint32_t order) = 0;

    /// Returns an entity's parent.
    /// @param id Entity to query.
    /// @return The parent, or INVALID_ENTITY for a root or an unknown entity.
    virtual EntityID GetParent(EntityID id) = 0;

    /// @}

    /// @name Transforms
    /// @{

    /// Reads an entity's transform relative to its parent.
    /// @param id               Entity to query.
    /// @param[out] outPosition Receives the local position.
    /// @param[out] outRotation Receives the local rotation, Euler degrees.
    /// @param[out] outScale    Receives the local scale.
    virtual void GetLocalTransform(EntityID id, vec3* outPosition, vec3* outRotation, vec3* outScale) = 0;

    /// Reads an entity's world transform, including all parents.
    /// @param id                Entity to query.
    /// @param[out] outTransform Receives the world matrix (row-major).
    virtual void GetWorldTransform(EntityID id, mat4* outTransform) = 0;

    /// Sets an entity's position relative to its parent.
    /// @param id       Entity to move.
    /// @param position New local position.
    virtual void SetLocalPosition(EntityID id, const vec3& position) = 0;

    /// Sets an entity's rotation relative to its parent.
    /// @param id           Entity to rotate.
    /// @param eulerDegrees New local rotation, Euler degrees.
    virtual void SetLocalRotation(EntityID id, const vec3& eulerDegrees) = 0;

    /// Sets an entity's scale relative to its parent.
    /// @param id    Entity to scale.
    /// @param scale New local scale.
    virtual void SetLocalScale(EntityID id, const vec3& scale) = 0;

    /// Copies an entity's name into a buffer.
    ///
    /// An unknown entity gets an empty string. Nothing is written with a null
    /// buffer or a size of 0.
    /// @param id             Entity to query.
    /// @param[out] outBuffer Receives the null-terminated name, truncated to fit.
    /// @param bufferSize     Size of @p outBuffer in bytes (64 fits any name).
    virtual void GetEntityName(EntityID id, char* outBuffer, uint32_t bufferSize) = 0;

    /// Lists the entities without a parent, in sibling order. Uses the buffer
    /// convention: the first @p maxCount roots in order.
    /// @param[out] outBuffer Receives the root IDs, or null to only count.
    /// @param maxCount       Capacity of @p outBuffer.
    /// @return Number of IDs written, or the total number of roots if @p outBuffer is null.
    virtual uint32_t GetRootEntities(EntityID* outBuffer, uint32_t maxCount) = 0;

    /// @}

    /// @name Materials
    /// @{

    /// Assigns a material asset (.noxmat) and an optional per-entity tint override.
    ///
    /// The material doesn't have to be loaded: an unloaded material draws white.
    /// @param id           Entity to change.
    /// @param material     Material asset, or INVALID_ASSET to remove the MaterialComponent.
    /// @param tintOverride Packed RGBA tint; 0xFFFFFFFF means no override (full white).
    virtual void SetMaterial(EntityID id, AssetID material, uint32_t tintOverride = 0xFFFFFFFF) = 0;

    /// Reads an entity's material asset and tint override.
    ///
    /// Outputs INVALID_ASSET / 0xFFFFFFFF if the entity has no MaterialComponent.
    /// @param id               Entity to query.
    /// @param[out] outMaterial Receives the material asset; may be null.
    /// @param[out] outTint     Receives the tint override; may be null.
    virtual void GetMaterial(EntityID id, AssetID* outMaterial, uint32_t* outTint) = 0;

    /// @}

    /// @name Meshes
    /// @{

    /// Assigns the mesh asset an entity draws.
    ///
    /// The ID doesn't have to be loaded, or even exist: an unresolved mesh simply isn't drawn.
    /// @param id   Entity to change.
    /// @param mesh Mesh asset, or INVALID_ASSET to remove the MeshComponent.
    virtual void SetMesh(EntityID id, AssetID mesh) = 0;

    /// Reads an entity's mesh asset.
    /// @param id           Entity to query.
    /// @param[out] outMesh Receives the mesh asset; untouched if absent. May be
    ///                     null to only test for the component.
    /// @return False if the entity has no MeshComponent.
    virtual bool GetMesh(EntityID id, AssetID* outMesh) = 0;

    /// @}

    /// @name Rigidbodies
    /// @{

    /// Stores an entity's rigidbody settings.
    ///
    /// Bodies are created from these settings in Play mode (PhysicsSync).
    /// @param id   Entity to change.
    /// @param desc Settings to store, or nullptr to remove the RigidBodyComponent.
    virtual void SetRigidBody(EntityID id, const RigidBodyDesc* desc) = 0;

    /// Reads an entity's rigidbody settings.
    /// @param id           Entity to query.
    /// @param[out] outDesc Receives the settings; untouched if absent. May be
    ///                     null to only test for the component.
    /// @return False if the entity has no RigidBodyComponent.
    virtual bool GetRigidBody(EntityID id, RigidBodyDesc* outDesc) = 0;

    /// @}

    /// @name Cameras
    /// @{

    /// Stores an entity's camera settings.
    ///
    /// The camera views the scene from the entity's world transform.
    /// @param id   Entity to change.
    /// @param desc Settings to store, or nullptr to remove the CameraComponent.
    virtual void SetCamera(EntityID id, const CameraDesc* desc) = 0;

    /// Reads an entity's camera settings.
    /// @param id           Entity to query.
    /// @param[out] outDesc Receives the settings; untouched if absent. May be
    ///                     null to only test for the component.
    /// @return False if the entity has no CameraComponent.
    virtual bool GetCamera(EntityID id, CameraDesc* outDesc) = 0;

    /// Returns the camera the game is seen through.
    /// @param[out] outPrimaryCount Optional; receives how many primary cameras
    ///                             exist, so the editor can warn about more than one.
    /// @return The entity with a primary camera and the lowest EntityID, or INVALID_ENTITY.
    virtual EntityID GetPrimaryCamera(uint32_t* outPrimaryCount = nullptr) = 0;

    /// @}

    /// @name Debug showcase
    /// A marker component: game.dll draws its debug-draw demo only in a scene
    /// that has an entity with it, centred on that entity.
    /// @{

    /// Adds or removes the showcase marker.
    /// @param id      Entity to change.
    /// @param enabled True adds the marker, false removes it.
    virtual void SetDebugShowcase(EntityID id, bool enabled) = 0;

    /// Returns whether an entity has the showcase marker.
    /// @param id Entity to query.
    /// @return True if the marker is present.
    virtual bool HasDebugShowcase(EntityID id) = 0;

    /// Finds the showcase entity.
    /// @return The entity with the marker (lowest EntityID if several), or INVALID_ENTITY.
    virtual EntityID FindDebugShowcase() = 0;

    /// @}

    /// @name Generic components
    /// Reflected components stored by type ID in type-erased pools owned by
    /// the scene. game.dll components live here.
    ///
    /// A pool remembers each type's size and alignment, never a pointer into
    /// the DLL that declared it, so the data survives a game.dll hot reload as
    /// plain bytes (components are trivially copyable). After a reload,
    /// DropMismatchedComponentTypes (component_layout.hpp) removes types whose
    /// layout changed.
    ///
    /// Pointers returned by AddComponent() and GetComponentData() stay valid
    /// until the next AddComponent() or RemoveComponent() of the same type (the
    /// pool may grow or move its last element), or until the entity is
    /// destroyed. Main thread only.
    /// @{

    /// Adds a component with its default value (`info.construct`).
    /// @param id   Entity to change.
    /// @param info Type description.
    /// @return The component's data. If the entity already has it, the
    ///         existing data, unchanged. Nullptr for an invalid entity, an
    ///         invalid @p info, an alignment above 16, or a size/alignment that
    ///         differs from the existing pool.
    virtual void* AddComponent(EntityID id, const ComponentInfo& info) = 0;

    /// Removes a component from an entity.
    /// @param id   Entity to change.
    /// @param type Component type.
    /// @return False if the entity didn't have it.
    virtual bool RemoveComponent(EntityID id, ComponentTypeID type) = 0;

    /// Returns whether an entity has a component.
    /// @param id   Entity to query.
    /// @param type Component type.
    /// @return True if present.
    virtual bool HasComponent(EntityID id, ComponentTypeID type) = 0;

    /// Returns a component's data.
    /// @param id           Entity to query.
    /// @param type         Component type.
    /// @param expectedSize sizeof the caller's type; guards against a stale type after a reload.
    /// @return The data, or nullptr if the entity doesn't have the component
    ///         or @p expectedSize isn't the pool's size.
    virtual void* GetComponentData(EntityID id, ComponentTypeID type, uint32_t expectedSize) = 0;

    /// Lists the generic components on an entity, in the order their pools
    /// were created. Uses the buffer convention.
    /// @param id             Entity to query.
    /// @param[out] outBuffer Receives the type IDs, or null to only count.
    /// @param maxCount       Capacity of @p outBuffer.
    /// @return Number written, or the total if @p outBuffer is null.
    virtual uint32_t GetComponentTypes(EntityID id, ComponentTypeID* outBuffer, uint32_t maxCount) = 0;

    /// Lists every entity with a component, in unspecified order. Uses the buffer convention.
    /// @param type           Component type.
    /// @param[out] outBuffer Receives the entity IDs, or null to only count.
    /// @param maxCount       Capacity of @p outBuffer.
    /// @return Number written, or the total if @p outBuffer is null.
    virtual uint32_t GetEntitiesWith(ComponentTypeID type, EntityID* outBuffer, uint32_t maxCount) = 0;

    /// Returns the size and alignment of a type's pool.
    /// @param type              Component type.
    /// @param[out] outSize      Receives the size in bytes; may be null.
    /// @param[out] outAlignment Receives the alignment in bytes; may be null.
    /// @return False if no pool exists for the type.
    virtual bool GetComponentLayout(ComponentTypeID type, uint32_t* outSize, uint32_t* outAlignment) = 0;

    /// Removes a component from every entity and forgets the pool's layout.
    /// @param type Component type.
    /// @return Number of instances removed.
    virtual uint32_t RemoveComponentType(ComponentTypeID type) = 0;

    /// @}

    /// @name Component registry and unresolved components
    /// @{

    /// Sets the registry that describes the scene's generic components.
    ///
    /// The scene only stores the pointer and never calls into it;
    /// SceneSerializer uses it to read and write components by field name.
    /// @param registry The registry, or nullptr. With nullptr the serializer
    ///                 keeps every component it loads as unresolved.
    virtual void SetComponentRegistry(const ComponentRegistry* registry) = 0;

    /// Registers the engine's own components (nox.Transform, ...) as ComponentOwner::Engine.
    ///
    /// Call once at startup, before loading a scene or game.dll. Their
    /// descriptions live in engine.scene.dll, so the scene module must
    /// outlive the registration.
    /// @param registry Registry to add them to.
    /// @return Number of components registered.
    virtual uint32_t RegisterComponents(ComponentRegistry& registry) = 0;

    /// Returns the registry set with SetComponentRegistry().
    /// @return The registry, or nullptr if none is set.
    virtual const ComponentRegistry* GetComponentRegistry() = 0;

    /// Stores a component whose type isn't registered, as raw JSON.
    ///
    /// Happens when game.dll isn't loaded or the component was removed from
    /// the code. Keeping the JSON means saving writes it back unchanged
    /// instead of losing it. Replaces an existing entry with the same name.
    /// @param id   Entity to change.
    /// @param name Component name.
    /// @param json Component data as JSON, or nullptr to remove the entry.
    virtual void SetUnresolvedComponent(EntityID id, const char* name, const char* json) = 0;

    /// Returns how many unresolved components an entity has.
    /// @param id Entity to query.
    /// @return Number of unresolved components.
    virtual uint32_t GetUnresolvedComponentCount(EntityID id) = 0;

    /// Reads one unresolved component.
    /// @param id           Entity to query.
    /// @param index        Index in [0, GetUnresolvedComponentCount()).
    /// @param[out] outName Receives the component name.
    /// @param[out] outJson Receives the JSON. Both pointers stay valid until
    ///                     the entity's unresolved components change.
    /// @return False for an index out of range (outputs untouched).
    virtual bool GetUnresolvedComponent(EntityID id, uint32_t index, const char** outName, const char** outJson) = 0;

    /// @}

    /// @name Entity UUIDs
    /// Every entity has a UUID (entity_uuid.hpp), generated by CreateEntity()
    /// and unique within the scene. It survives save and load, Play and Stop,
    /// and an undo that recreates a deleted entity. The EntityID does not.
    /// @{

    /// Returns an entity's UUID.
    /// @param id Entity to query.
    /// @return The UUID, or INVALID_ENTITY_UUID for an unknown entity.
    virtual EntityUUID GetEntityUUID(EntityID id) = 0;

    /// Finds an entity by UUID.
    /// @param uuid UUID to search for.
    /// @return The entity, or INVALID_ENTITY.
    virtual EntityID FindEntityByUUID(const EntityUUID& uuid) = 0;

    /// Replaces an entity's UUID.
    ///
    /// Used by the serializer to give a loaded entity its saved UUID. Setting
    /// an entity's own UUID again is a no-op that returns true.
    /// @param id   Entity to change.
    /// @param uuid New UUID.
    /// @return False (nothing changed) for an unknown entity,
    ///         INVALID_ENTITY_UUID, or a UUID another entity already has.
    virtual bool SetEntityUUID(EntityID id, const EntityUUID& uuid) = 0;

    /// @}

    /// @name Typed wrappers for gameplay code
    /// T must be declared with NOX_COMPONENT. The ID is computed at compile
    /// time and sizeof(T) is checked, so a stale layout reads as "absent".
    /// @code
    /// if (auto* hp = scene->Get<Health>(entity)) hp->current -= damage;
    /// @endcode
    /// @{

    /// Adds a component with its default value; see AddComponent().
    /// @tparam T Component type, declared with NOX_COMPONENT.
    /// @param id Entity to change.
    /// @return The component, the existing one if already present, or nullptr on failure.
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

    /// Returns a component; see GetComponentData().
    /// @tparam T Component type, declared with NOX_COMPONENT.
    /// @param id Entity to query.
    /// @return The component, or nullptr if absent or its layout is stale.
    template <typename T>
    T* Get(const EntityID id) {
        return static_cast<T*>(GetComponentData(id, ComponentID<T>(), static_cast<uint32_t>(sizeof(T))));
    }

    /// Returns whether an entity has a component with the current layout.
    /// @tparam T Component type, declared with NOX_COMPONENT.
    /// @param id Entity to query.
    /// @return True if Get<T>() would return non-null.
    template <typename T>
    bool Has(const EntityID id) { return Get<T>(id) != nullptr; }

    /// Removes a component; see RemoveComponent().
    /// @tparam T Component type, declared with NOX_COMPONENT.
    /// @param id Entity to change.
    /// @return False if the entity didn't have it.
    template <typename T>
    bool Remove(const EntityID id) { return RemoveComponent(id, ComponentID<T>()); }

    /// @}
};