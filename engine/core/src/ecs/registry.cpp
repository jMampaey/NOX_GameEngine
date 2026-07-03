#include "registry.hpp"

EntityID Registry::CreateEntity() {
    entt::entity handle = m_registry.create();
    return static_cast<EntityID>(handle);
}

void Registry::DestroyEntity(EntityID entity) {
    if (const entt::entity handle = static_cast<entt::entity>(entity); m_registry.valid(handle))
        m_registry.destroy(handle);
}

bool Registry::IsValid(EntityID entity) const {
    return m_registry.valid(static_cast<entt::entity>(entity));
}
