#pragma once

#include <entt/entt.hpp>
#include <types.hpp>

class Registry {
public:
    EntityID CreateEntity();

    void DestroyEntity(EntityID entity);

    [[nodiscard]] bool IsValid(EntityID entity) const;

    // Component access - stays inside the DLL, never crosses the boundary
    template<typename T, typename... Args>
    T& AddComponent(const EntityID entity, Args&&... args) {
        return m_registry.emplace<T>(ToHandle(entity), std::forward<Args>(args)...);
    }

    template<typename T>
    T* GetComponent(const EntityID entity) { return m_registry.try_get<T>(ToHandle(entity)); }

    template<typename T>
    void RemoveComponent(const EntityID entity) { m_registry.remove<T>(ToHandle(entity)); }

    template<typename... T, typename Func>
    void View(Func&& func) {
        m_registry.view<T...>().each([&](entt::entity, T&... components) { func(components...); });
    }


    entt::registry& Raw() { return m_registry; }

private:
    entt::registry m_registry;

    static entt::entity ToHandle(const EntityID entity) { return entt::entity{entity}; }
};
