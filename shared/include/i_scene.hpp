#pragma once

#include "i_module.hpp"
#include "types.hpp"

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
    // Assign a material asset handle and an optional per-entity tint override
    // to an entity. tintOverride=0xFFFFFFFF means no override (full white).
    // Passing INVALID_MATERIAL removes any existing MaterialComponent.
    virtual void SetMaterial(EntityID id, MaterialHandle handle, uint32_t tintOverride = 0xFFFFFFFF) = 0;

    // Retrieve the material handle and tint override for an entity.
    // Outputs INVALID_MATERIAL / 0xFFFFFFFF if the entity has no MaterialComponent.
    // Either out-pointer may be null if the caller doesn't need that value.
    virtual void GetMaterial(EntityID id, MaterialHandle* outHandle, uint32_t* outTint) = 0;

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
};