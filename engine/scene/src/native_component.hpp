#pragma once

#include "ecs/registry.hpp"
#include "reflection.hpp"

#include <span>

// ── native_component.hpp ───────────────────────────────────────────────────
//
// Engine components (Phase 17, Step 5, Decision A) stay in EnTT storage — the
// typed IScene calls read them every frame — and are reflected like any
// component. The native table lets the generic IScene calls reach them:
// GetComponentData returns a pointer straight into EnTT's storage, so the
// reflected struct IS the EnTT component.
//
// An engine component is one header in engine/scene/src/components/:
//
//     struct LightComponent {
//         vec3  color     = {1.f, 1.f, 1.f};
//         float intensity = 1.f;
//     };
//     NOX_ENGINE_COMPONENT(LightComponent, "nox.Light", 70, color, intensity)
//
// The macro is NOX_COMPONENT plus a native-table entry. The number orders the
// engine components in the Inspector and in saved files (lower first); the
// existing ones use 10, 20, 30… so new ones fit between. Every header in that
// folder is compiled into engine.scene automatically (engine/scene/CMakeLists).
//
//   NOX_REQUIRED_ENGINE_COMPONENT  — every entity has it; can't be removed
//   NOX_ENGINE_TAG_COMPONENT       — no reflected fields
//   NOX_ENGINE_COMPONENT_FIELDS    — the struct and its NoxComponentName live
//                                    in a shared header (types.hpp), so game
//                                    code and engine.systems can Get<T> it
//                                    without seeing this folder (Phase 29,
//                                    nox.CharacterController)
//
// Like NOX_COMPONENT, the macros live in headers (everything they define is
// inline) and must be used at global scope with the type's unqualified name.
// game.dll never compiles these headers, so it never registers nox.*.

struct NativeComponent {
    ComponentTypeID id        = INVALID_COMPONENT_TYPE;
    uint32_t        size      = 0;
    uint32_t        alignment = 0;
    uint32_t        order     = 0; // Inspector / file order among engine components
    void*    (*get)(Registry& registry, EntityID entity)    = nullptr; // nullptr if absent
    void     (*add)(Registry& registry, EntityID entity)    = nullptr; // default value; no-op if present
    bool     (*remove)(Registry& registry, EntityID entity) = nullptr; // false if absent or required
    uint32_t (*list)(Registry& registry, EntityID* outBuffer, uint32_t maxCount) = nullptr;
};

namespace native_detail {

    // Filled during static initialisation by the macros, kept sorted by
    // order. One per module (inline, never exported), like the reflection
    // component list. Fixed capacity: no allocation at static-init time.
    struct NativeTable {
        static constexpr uint32_t kCapacity = 64;
        NativeComponent entries[kCapacity] = {};
        uint32_t        count              = 0;
        bool            overflow           = false;
    };

    inline NativeTable& Table() {
        static NativeTable table;
        return table;
    }

    template <typename T>
    void* Get(Registry& registry, const EntityID entity) {
        return registry.GetComponent<T>(entity);
    }

    template <typename T>
    void Add(Registry& registry, const EntityID entity) {
        if (!registry.GetComponent<T>(entity)) registry.AddComponent<T>(entity);
    }

    template <typename T>
    bool Remove(Registry& registry, const EntityID entity) {
        if (!registry.GetComponent<T>(entity)) return false;
        registry.RemoveComponent<T>(entity);
        return true;
    }

    // Required components: every entity has one (CreateEntity adds it)
    inline bool NeverRemove(Registry&, EntityID) { return false; }

    template <typename T>
    uint32_t List(Registry& registry, EntityID* outBuffer, const uint32_t maxCount) {
        uint32_t count = 0;
        for (const entt::entity handle : registry.Raw().view<T>()) {
            if (outBuffer) {
                if (count >= maxCount) break;
                outBuffer[count] = static_cast<EntityID>(handle);
            }
            ++count;
        }
        return count;
    }

    template <typename T>
    struct AutoRegister {
        AutoRegister(const uint32_t order, const bool required) {
            NativeTable& table = Table();
            if (table.count >= NativeTable::kCapacity) {
                table.overflow = true;
                return;
            }
            NativeComponent native;
            native.id        = ComponentID<T>();
            native.size      = static_cast<uint32_t>(sizeof(T));
            native.alignment = static_cast<uint32_t>(alignof(T));
            native.order     = order;
            native.get       = &Get<T>;
            native.add       = &Add<T>;
            native.remove    = required ? &NeverRemove : &Remove<T>;
            native.list      = &List<T>;

            // Insert sorted by order (then id, so equal orders are still stable)
            uint32_t at = table.count;
            while (at > 0 && (table.entries[at - 1].order > order ||
                              (table.entries[at - 1].order == order && table.entries[at - 1].id > native.id))) {
                table.entries[at] = table.entries[at - 1];
                --at;
            }
            table.entries[at] = native;
            ++table.count;
        }
    };

} // namespace native_detail

// Every engine component in this module, sorted by order
inline std::span<const NativeComponent> NativeComponents() {
    const native_detail::NativeTable& table = native_detail::Table();
    return {table.entries, table.count};
}

#define NOX_ENGINE_COMPONENT(Type, Name, Order, ...)                                         \
    NOX_COMPONENT(Type, Name, __VA_ARGS__)                                                   \
    inline const ::native_detail::AutoRegister<Type> NOX_PP_CAT(noxNativeAutoRegister_, Type){Order, false};

#define NOX_REQUIRED_ENGINE_COMPONENT(Type, Name, Order, ...)                                \
    NOX_COMPONENT(Type, Name, __VA_ARGS__)                                                   \
    inline const ::native_detail::AutoRegister<Type> NOX_PP_CAT(noxNativeAutoRegister_, Type){Order, true};

#define NOX_ENGINE_TAG_COMPONENT(Type, Name, Order)                                          \
    NOX_TAG_COMPONENT(Type, Name)                                                            \
    inline const ::native_detail::AutoRegister<Type> NOX_PP_CAT(noxNativeAutoRegister_, Type){Order, false};

#define NOX_ENGINE_COMPONENT_FIELDS(Type, Order, ...)                                        \
    NOX_COMPONENT_FIELDS(Type, __VA_ARGS__)                                                  \
    inline const ::native_detail::AutoRegister<Type> NOX_PP_CAT(noxNativeAutoRegister_, Type){Order, false};