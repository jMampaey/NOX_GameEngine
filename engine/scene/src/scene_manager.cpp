#include "scene_manager.hpp"

#include "math.hpp"
#include "component_registry.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <vector>

// Entity lifecycle

EntityID SceneManager::CreateEntity(const char* entityName) {
    const EntityID entity = m_registry.CreateEntity();

    auto& [name, parent, order] = m_registry.AddComponent<SceneNodeComponent>(entity);
    strncpy_s(name, sizeof(name), entityName ? entityName : "Entity", _TRUNCATE);
    parent = INVALID_ENTITY;
    order = 0; // Set explicitly via SetSiblingOrder; default to 0

    m_registry.AddComponent<TransformComponent>(entity);

    // A fresh UUID. A collision of two random 122-bit values won't happen,
    // but the loop costs nothing and keeps the map's invariant unconditional.
    EntityUUID uuid = EntityUUID::Generate();
    while (m_uuidToEntity.contains(uuid)) uuid = EntityUUID::Generate();
    m_registry.AddComponent<EntityUUIDComponent>(entity, uuid);
    m_uuidToEntity[uuid] = entity;

    return entity;
}

void SceneManager::DestroyEntity(const EntityID entity) {
    // Re-parent any children to this entity's parent before destroying
    const auto* node = m_registry.GetComponent<SceneNodeComponent>(entity);
    if (!node) return;

    const EntityID newParent = node->parent;

    // Use raw registry to find and re-parent children
    for (const auto view = m_registry.Raw().view<SceneNodeComponent>(); const auto childEntity: view) {
        if (auto& [name, parent, order] = view.get<SceneNodeComponent>(childEntity);
            parent == entity) parent = newParent;
    }

    if (const auto* id = m_registry.GetComponent<EntityUUIDComponent>(entity)) m_uuidToEntity.erase(id->uuid);
    RemoveAllGenericComponents(entity);
    m_unresolved.erase(entity);
    m_registry.DestroyEntity(entity);
}

SceneManager::SceneManager() {
    // The scene's own registry: the engine components, always available to
    // the serializer even when nobody called SetComponentRegistry (Step 5c)
    RegisterComponents(m_engineComponents);
}

void SceneManager::Clear() {
    m_registry.Raw().clear();
    // Instances go; pool layouts stay, so a reloaded game.dll can still be
    // checked against them
    ClearPools();
    m_unresolved.clear();
    m_uuidToEntity.clear();
}

void SceneManager::Shutdown() {
    m_registry.Raw().clear();
    m_pools.clear();
    m_unresolved.clear();
    m_uuidToEntity.clear();
}

// Hierarchy

void SceneManager::SetParent(const EntityID child, const EntityID newParent) {
    // Guard against cycles: walk up from newParent and reject if child is found.
    // e.g. SetParent(A, B) where B is already a descendant of A would create an
    // infinite loop in any hierarchy traversal.
    EntityID ancestor = newParent;
    while (ancestor != INVALID_ENTITY && m_registry.IsValid(ancestor)) {
        if (ancestor == child) return; // would create a cycle — silently reject
        const auto* node = m_registry.GetComponent<SceneNodeComponent>(ancestor);
        ancestor = node ? node->parent : INVALID_ENTITY;
    }

    if (auto* node = m_registry.GetComponent<SceneNodeComponent>(child)) node->parent = newParent;
}

void SceneManager::GetChildren(const EntityID entity, EntityID* outBuffer, const uint32_t capacity,
                               uint32_t* outCount) {
    uint32_t count = 0;

    for (const auto view = m_registry.Raw().view<SceneNodeComponent>(); auto e: view) {
        if (const auto& [name, parent, order] = view.get<SceneNodeComponent>(e); parent == entity) {
            if (outBuffer && count < capacity) outBuffer[count] = static_cast<EntityID>(e);
            ++count;
        }
    }

    const uint32_t written = count < capacity ? count : capacity;
    if (outBuffer && written > 0)
        std::sort(outBuffer, outBuffer + written, [&](EntityID a, EntityID b) {
            const auto* na = m_registry.GetComponent<SceneNodeComponent>(a);
            const auto* nb = m_registry.GetComponent<SceneNodeComponent>(b);
            return na->order < nb->order;
        });

    if (outCount) *outCount = count;
}

void SceneManager::SetSiblingOrder(const EntityID entity, const uint32_t order) {
    if (auto* node = m_registry.GetComponent<SceneNodeComponent>(entity)) node->order = order;
}

EntityID SceneManager::GetParent(const EntityID entity) {
    const auto* node = m_registry.GetComponent<SceneNodeComponent>(entity);
    return node ? node->parent : INVALID_ENTITY;
}

uint32_t SceneManager::GetRootEntities(EntityID* outBuffer, const uint32_t maxCount) {
    uint32_t count = 0;

    for (const auto view = m_registry.Raw().view<SceneNodeComponent>(); auto e: view) {
        if (const auto& [name, parent, order] = view.get<SceneNodeComponent>(e);
            parent == INVALID_ENTITY && count < maxCount) {
            if (outBuffer) outBuffer[count] = static_cast<EntityID>(e);
            ++count;
        }
    }

    if (outBuffer)
        std::sort(outBuffer, outBuffer + count, [&](EntityID a, EntityID b) {
            const auto* na = m_registry.GetComponent<SceneNodeComponent>(a);
            const auto* nb = m_registry.GetComponent<SceneNodeComponent>(b);
            return na->order < nb->order;
        });

    return count;
}

mat4 SceneManager::LocalTransform(const EntityID entity) {
    const auto* transform = m_registry.GetComponent<TransformComponent>(entity);
    if (!transform) return Math::Identity();
    return Math::TRS(transform->position, transform->rotation, transform->scale);
}

uint32_t SceneManager::GetSiblingCount(const EntityID parent) {
    uint32_t count = 0;
    for (const auto view = m_registry.Raw().view<SceneNodeComponent>(); const auto e: view) if (
        view.get<SceneNodeComponent>(e).parent == parent) ++count;
    return count;
}

// Transforms

void SceneManager::GetLocalTransform(const EntityID entity, vec3* outPosition, vec3* outRotation, vec3* outScale) {
    const auto* transform = m_registry.GetComponent<TransformComponent>(entity);
    if (!transform) return;
    if (outPosition) *outPosition = transform->position;
    if (outRotation) *outRotation = transform->rotation;
    if (outScale) *outScale = transform->scale;
}

void SceneManager::GetWorldTransform(const EntityID entity, mat4* outTransform) {
    if (!outTransform) return;

    // Walk up the parent chain accumulating local transforms
    // Start from the root and multiply down to avoid repeated traversal
    std::vector<EntityID> chain;
    EntityID current = entity;

    while (current != INVALID_ENTITY && m_registry.IsValid(current)) {
        chain.push_back(current);
        const auto* node = m_registry.GetComponent<SceneNodeComponent>(current);
        current = node ? node->parent : INVALID_ENTITY;
    }

    mat4 result = Math::Identity();
    for (int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
        result = Math::MatMul(LocalTransform(chain[i]), result);
    }

    *outTransform = result;
}

void SceneManager::SetLocalPosition(const EntityID entity, const vec3& position) {
    if (auto* transform = m_registry.GetComponent<TransformComponent>(entity)) transform->position = position;
}

void SceneManager::SetLocalRotation(const EntityID entity, const vec3& rotation) {
    if (auto* transform = m_registry.GetComponent<TransformComponent>(entity)) transform->rotation = rotation;
}

void SceneManager::SetLocalScale(const EntityID entity, const vec3& scale) {
    if (auto* transform = m_registry.GetComponent<TransformComponent>(entity)) transform->scale = scale;
}

void SceneManager::GetEntityName(const EntityID entity, char* outBuffer, const uint32_t bufferSize) {
    const auto* node = m_registry.GetComponent<SceneNodeComponent>(entity);
    if (!outBuffer) return;
    if (!node || bufferSize == 0) {
        outBuffer[0] = '\0';
        return;
    }
    strncpy_s(outBuffer, bufferSize, node->name, bufferSize - 1);
}

// Materials

void SceneManager::SetMaterial(const EntityID entity, const AssetID material, const uint32_t tintOverride) {
    if (!m_registry.IsValid(entity)) return;

    if (!material.IsValid()) {
        // Passing INVALID_ASSET removes any existing assignment
        m_registry.RemoveComponent<MaterialComponent>(entity);
        return;
    }

    if (auto* mat = m_registry.GetComponent<MaterialComponent>(entity)) {
        // Already has a component — update in place
        mat->material     = material;
        mat->tintOverride = tintOverride;
    } else {
        auto& mat2        = m_registry.AddComponent<MaterialComponent>(entity);
        mat2.material     = material;
        mat2.tintOverride = tintOverride;
    }
}

void SceneManager::GetMaterial(const EntityID entity, AssetID* outMaterial, uint32_t* outTint) {
    const auto* mat = m_registry.GetComponent<MaterialComponent>(entity);
    if (outMaterial) *outMaterial = mat ? mat->material     : INVALID_ASSET;
    if (outTint)     *outTint     = mat ? mat->tintOverride : 0xFFFFFFFF;
}

// Names and queries

void SceneManager::SetEntityName(const EntityID entity, const char* name) {
    if (!name) return;
    if (auto* node = m_registry.GetComponent<SceneNodeComponent>(entity))
        strncpy_s(node->name, sizeof(node->name), name, _TRUNCATE);
}

uint32_t SceneManager::GetAllEntities(EntityID* outBuffer, const uint32_t maxCount) {
    const auto view = m_registry.Raw().view<SceneNodeComponent>();
    if (!outBuffer) return static_cast<uint32_t>(view.size());

    uint32_t written = 0;
    for (const auto e : view) {
        if (written >= maxCount) break;
        outBuffer[written++] = static_cast<EntityID>(e);
    }
    return written;
}

EntityID SceneManager::FindEntityByName(const char* name) {
    if (!name) return INVALID_ENTITY;
    for (const auto view = m_registry.Raw().view<SceneNodeComponent>(); const auto e : view)
        if (strcmp(view.get<SceneNodeComponent>(e).name, name) == 0) return static_cast<EntityID>(e);
    return INVALID_ENTITY;
}

// Entity UUIDs (Phase 20)

EntityUUID SceneManager::GetEntityUUID(const EntityID entity) {
    const auto* id = m_registry.GetComponent<EntityUUIDComponent>(entity);
    return id ? id->uuid : INVALID_ENTITY_UUID;
}

EntityID SceneManager::FindEntityByUUID(const EntityUUID& uuid) {
    if (!uuid.IsValid()) return INVALID_ENTITY;
    const auto it = m_uuidToEntity.find(uuid);
    return it != m_uuidToEntity.end() ? it->second : INVALID_ENTITY;
}

bool SceneManager::SetEntityUUID(const EntityID entity, const EntityUUID& uuid) {
    if (!uuid.IsValid()) return false;
    auto* id = m_registry.GetComponent<EntityUUIDComponent>(entity);
    if (!id) return false;
    if (id->uuid == uuid) return true;
    if (m_uuidToEntity.contains(uuid)) return false; // another entity has it

    m_uuidToEntity.erase(id->uuid);
    id->uuid = uuid;
    m_uuidToEntity[uuid] = entity;
    return true;
}

// Meshes

void SceneManager::SetMesh(const EntityID entity, const AssetID mesh) {
    if (!m_registry.IsValid(entity)) return;

    if (!mesh.IsValid()) {
        m_registry.RemoveComponent<MeshComponent>(entity);
        return;
    }

    if (auto* component = m_registry.GetComponent<MeshComponent>(entity)) component->mesh = mesh;
    else m_registry.AddComponent<MeshComponent>(entity).mesh = mesh;
}

bool SceneManager::GetMesh(const EntityID entity, AssetID* outMesh) {
    // A nox.Mesh added in the Inspector starts with no asset ("(none)"): to every
    // typed caller (rendering, asset requests, the v1 serializer) that is "no mesh"
    const auto* component = m_registry.GetComponent<MeshComponent>(entity);
    if (!component || !component->mesh.IsValid()) return false;
    if (outMesh) *outMesh = component->mesh;
    return true;
}

// Rigidbodies

void SceneManager::SetRigidBody(const EntityID entity, const RigidBodyDesc* desc) {
    if (!m_registry.IsValid(entity)) return;

    if (!desc) {
        m_registry.RemoveComponent<RigidBodyComponent>(entity);
        return;
    }

    if (auto* component = m_registry.GetComponent<RigidBodyComponent>(entity)) *component = *desc;
    else m_registry.AddComponent<RigidBodyComponent>(entity, *desc);
}

bool SceneManager::GetRigidBody(const EntityID entity, RigidBodyDesc* outDesc) {
    const auto* component = m_registry.GetComponent<RigidBodyComponent>(entity);
    if (!component) return false;
    if (outDesc) *outDesc = *component;
    return true;
}

// Cameras

void SceneManager::SetCamera(const EntityID entity, const CameraDesc* desc) {
    if (!m_registry.IsValid(entity)) return;

    if (!desc) {
        m_registry.RemoveComponent<CameraComponent>(entity);
        return;
    }

    if (auto* component = m_registry.GetComponent<CameraComponent>(entity)) *component = *desc;
    else m_registry.AddComponent<CameraComponent>(entity, *desc);
}

bool SceneManager::GetCamera(const EntityID entity, CameraDesc* outDesc) {
    const auto* component = m_registry.GetComponent<CameraComponent>(entity);
    if (!component) return false;
    if (outDesc) *outDesc = *component;
    return true;
}

EntityID SceneManager::GetPrimaryCamera(uint32_t* outPrimaryCount) {
    // Every entity is checked (not the first hit) so the count is right and the
    // winner doesn't depend on the unspecified order of GetAllEntities
    std::vector<EntityID> entities(GetAllEntities(nullptr, 0));
    entities.resize(GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size())));

    EntityID best  = INVALID_ENTITY;
    uint32_t count = 0;
    for (const EntityID entity : entities) {
        const auto* component = m_registry.GetComponent<CameraComponent>(entity);
        if (!component || !component->primary) continue;
        ++count;
        if (best == INVALID_ENTITY || entity < best) best = entity;
    }

    if (outPrimaryCount) *outPrimaryCount = count;
    return best;
}

// Debug showcase

void SceneManager::SetDebugShowcase(const EntityID entity, const bool enabled) {
    if (!m_registry.IsValid(entity)) return;
    const bool has = m_registry.GetComponent<DebugShowcaseComponent>(entity) != nullptr;
    if (enabled && !has) m_registry.AddComponent<DebugShowcaseComponent>(entity);
    if (!enabled && has) m_registry.RemoveComponent<DebugShowcaseComponent>(entity);
}

bool SceneManager::HasDebugShowcase(const EntityID entity) {
    return m_registry.GetComponent<DebugShowcaseComponent>(entity) != nullptr;
}

EntityID SceneManager::FindDebugShowcase() {
    std::vector<EntityID> entities(GetAllEntities(nullptr, 0));
    entities.resize(GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size())));

    EntityID best = INVALID_ENTITY;
    for (const EntityID entity : entities)
        if (HasDebugShowcase(entity) && (best == INVALID_ENTITY || entity < best)) best = entity;
    return best;
}

// ── Generic components (Phase 17, Step 3) ─────────────────────────────────

const NativeComponent* SceneManager::FindNative(const ComponentTypeID type) {
    for (const NativeComponent& native : NativeComponents()) {
        if (native.id == type) return &native;
    }
    return nullptr;
}

SceneManager::ComponentPool* SceneManager::FindPool(const ComponentTypeID type) {
    for (ComponentPool& pool : m_pools) {
        if (pool.id == type) return &pool;
    }
    return nullptr;
}

void SceneManager::RemoveFromPool(ComponentPool& pool, const EntityID entity) {
    const auto it = pool.index.find(entity);
    if (it == pool.index.end()) return;

    const uint32_t slot = it->second;
    const uint32_t last = static_cast<uint32_t>(pool.entities.size()) - 1;
    if (slot != last) {
        // Trivially copyable by contract (CheckComponentType), so a byte copy moves it
        std::memcpy(pool.data.data() + static_cast<size_t>(slot) * pool.size,
                    pool.data.data() + static_cast<size_t>(last) * pool.size, pool.size);
        pool.entities[slot]               = pool.entities[last];
        pool.index[pool.entities[slot]]   = slot;
    }
    pool.entities.pop_back();
    pool.data.resize(static_cast<size_t>(last) * pool.size);
    pool.index.erase(entity);
}

void SceneManager::RemoveAllGenericComponents(const EntityID entity) {
    for (ComponentPool& pool : m_pools) RemoveFromPool(pool, entity);
}

void SceneManager::ClearPools() {
    for (ComponentPool& pool : m_pools) {
        pool.data.clear();
        pool.entities.clear();
        pool.index.clear();
    }
}

void* SceneManager::AddComponent(const EntityID entity, const ComponentInfo& info) {
    if (entity == INVALID_ENTITY || !m_registry.IsValid(entity)) return nullptr;
    if (info.id == INVALID_COMPONENT_TYPE || info.size == 0 || info.alignment == 0 || info.construct == nullptr)
        return nullptr;

    // Engine components: EnTT constructs them (same default as info.construct)
    if (const NativeComponent* native = FindNative(info.id)) {
        if (native->size != info.size || native->alignment != info.alignment) return nullptr;
        native->add(m_registry, entity);
        return native->get(m_registry, entity);
    }

    // Pool storage comes from operator new, which aligns to this
    if (info.alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) return nullptr;

    ComponentPool* pool = FindPool(info.id);
    if (!pool) {
        ComponentPool created;
        created.id        = info.id;
        created.size      = info.size;
        created.alignment = info.alignment;
        if (info.name) strncpy_s(created.name, sizeof(created.name), info.name, _TRUNCATE);
        m_pools.push_back(std::move(created));
        pool = &m_pools.back();
    } else if (pool->size != info.size || pool->alignment != info.alignment) {
        return nullptr; // layout changed; see DropMismatchedComponentTypes
    }

    if (const auto it = pool->index.find(entity); it != pool->index.end())
        return pool->data.data() + static_cast<size_t>(it->second) * pool->size;

    const auto slot = static_cast<uint32_t>(pool->entities.size());
    pool->data.resize(static_cast<size_t>(slot + 1) * pool->size);
    pool->entities.push_back(entity);
    pool->index.emplace(entity, slot);

    void* data = pool->data.data() + static_cast<size_t>(slot) * pool->size;
    info.construct(data);
    return data;
}

bool SceneManager::RemoveComponent(const EntityID entity, const ComponentTypeID type) {
    if (const NativeComponent* native = FindNative(type))
        return m_registry.IsValid(entity) && native->remove(m_registry, entity);
    ComponentPool* pool = FindPool(type);
    if (!pool || !pool->index.contains(entity)) return false;
    RemoveFromPool(*pool, entity);
    return true;
}

bool SceneManager::HasComponent(const EntityID entity, const ComponentTypeID type) {
    if (const NativeComponent* native = FindNative(type))
        return m_registry.IsValid(entity) && native->get(m_registry, entity) != nullptr;
    const ComponentPool* pool = FindPool(type);
    return pool && pool->index.contains(entity);
}

void* SceneManager::GetComponentData(const EntityID entity, const ComponentTypeID type, const uint32_t expectedSize) {
    if (const NativeComponent* native = FindNative(type)) {
        if (native->size != expectedSize || !m_registry.IsValid(entity)) return nullptr;
        return native->get(m_registry, entity);
    }
    ComponentPool* pool = FindPool(type);
    if (!pool || pool->size != expectedSize) return nullptr;
    const auto it = pool->index.find(entity);
    if (it == pool->index.end()) return nullptr;
    return pool->data.data() + static_cast<size_t>(it->second) * pool->size;
}

uint32_t SceneManager::GetComponentTypes(const EntityID entity, ComponentTypeID* outBuffer, const uint32_t maxCount) {
    uint32_t count = 0;
    if (!m_registry.IsValid(entity)) return 0;

    // Engine components first, in table order
    for (const NativeComponent& native : NativeComponents()) {
        if (!native.get(m_registry, entity)) continue;
        if (outBuffer) {
            if (count >= maxCount) return count;
            outBuffer[count] = native.id;
        }
        ++count;
    }
    for (const ComponentPool& pool : m_pools) {
        if (!pool.index.contains(entity)) continue;
        if (outBuffer) {
            if (count >= maxCount) break;
            outBuffer[count] = pool.id;
        }
        ++count;
    }
    return count;
}

uint32_t SceneManager::GetEntitiesWith(const ComponentTypeID type, EntityID* outBuffer, const uint32_t maxCount) {
    if (const NativeComponent* native = FindNative(type)) return native->list(m_registry, outBuffer, maxCount);
    const ComponentPool* pool = FindPool(type);
    if (!pool) return 0;
    const auto total = static_cast<uint32_t>(pool->entities.size());
    if (!outBuffer) return total;
    const uint32_t written = total < maxCount ? total : maxCount;
    std::copy_n(pool->entities.begin(), written, outBuffer);
    return written;
}

bool SceneManager::GetComponentLayout(const ComponentTypeID type, uint32_t* outSize, uint32_t* outAlignment) {
    if (const NativeComponent* native = FindNative(type)) {
        if (outSize) *outSize = native->size;
        if (outAlignment) *outAlignment = native->alignment;
        return true;
    }
    const ComponentPool* pool = FindPool(type);
    if (!pool) return false;
    if (outSize) *outSize = pool->size;
    if (outAlignment) *outAlignment = pool->alignment;
    return true;
}

uint32_t SceneManager::RegisterComponents(ComponentRegistry& registry) {
    // Registers exactly the engine components: every NOX_COMPONENT in this
    // module's list that has a native-table entry (all engine components do,
    // Decision A). Filtering on the table — rather than registering the whole
    // list — matters in engine.tests / engine.soak, which compile this code
    // into an executable whose list also holds test components.
    uint32_t registered = 0;
    const LocalComponentList& local = GetLocalComponentList();
    for (uint32_t i = 0; i < local.componentCount; ++i) {
        const LocalComponentList::ComponentEntry& entry = local.components[i];
        if (!FindNative(entry.id)) continue;

        ValidationError error;
        const ComponentInfo* info = entry.build(error);
        if (!info) {
            Log::Error("Component '{}' not registered: {}", entry.name, error.message);
            continue;
        }
        if (const RegisterResult result = registry.Register(info, ComponentOwner::Engine);
            result != RegisterResult::Ok) {
            Log::Error("Component '{}' not registered: {}", entry.name, ToString(result));
            continue;
        }
        ++registered;
    }
    return registered;
}

void SceneManager::SetUnresolvedComponent(const EntityID entity, const char* name, const char* json) {
    if (!name || name[0] == '\0' || !m_registry.IsValid(entity)) return;

    std::vector<UnresolvedComponent>& list = m_unresolved[entity];
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->name != name) continue;
        if (json) it->json = json;
        else list.erase(it);
        if (list.empty()) m_unresolved.erase(entity);
        return;
    }
    if (json) list.push_back({name, json});
    else if (list.empty()) m_unresolved.erase(entity);
}

uint32_t SceneManager::GetUnresolvedComponentCount(const EntityID entity) {
    const auto it = m_unresolved.find(entity);
    return it == m_unresolved.end() ? 0 : static_cast<uint32_t>(it->second.size());
}

bool SceneManager::GetUnresolvedComponent(const EntityID entity, const uint32_t index, const char** outName,
                                          const char** outJson) {
    const auto it = m_unresolved.find(entity);
    if (it == m_unresolved.end() || index >= it->second.size()) return false;
    if (outName) *outName = it->second[index].name.c_str();
    if (outJson) *outJson = it->second[index].json.c_str();
    return true;
}

uint32_t SceneManager::RemoveComponentType(const ComponentTypeID type) {
    // Engine components are part of the engine, not of a game build: never
    // dropped as a type (their layout can't change under a running scene)
    if (FindNative(type)) return 0;
    for (auto it = m_pools.begin(); it != m_pools.end(); ++it) {
        if (it->id != type) continue;
        const auto removed = static_cast<uint32_t>(it->entities.size());
        m_pools.erase(it);
        return removed;
    }
    return 0;
}

// Factory functions

extern "C" __declspec(dllexport) IScene* CreateScene() { return new SceneManager(); }

extern "C" __declspec(dllexport) void DestroyScene(const IScene* scene) { delete scene; }