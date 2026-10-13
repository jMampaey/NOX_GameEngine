#pragma once

#include "reflection.hpp"
#include "log.hpp"

#include <cstdint>

/// @file
/// ComponentRegistry: every component type the running engine knows about.

/// Which side registered a component.
enum class ComponentOwner : uint8_t {
    Engine, ///< Declared in the engine (nox.*).
    Game,   ///< Declared in game.dll; removed whenever game.dll unloads.
};

/// Outcome of ComponentRegistry::Register.
enum class RegisterResult : uint8_t {
    Ok,            ///< Registered.
    InvalidInfo,   ///< Null, missing name/fields/construct, or id != HashComponentName(name).
    InvalidName,   ///< Empty, or a character other than A-Z a-z 0-9 . _
    DuplicateName, ///< A component with this name is already registered.
    HashCollision, ///< A different name already has this ComponentTypeID.
    Full,          ///< The registry is at ComponentRegistry::kCapacity.
};

/// Returns a readable name for a RegisterResult, for log lines.
/// @param result The result.
/// @return Its name, e.g. "DuplicateName".
const char* ToString(RegisterResult result);

/// Every component type the running engine knows about, looked up by ComponentTypeID or by name.
///
/// One instance, owned by the engine. game.dll reaches it through
/// GameContext::components and registers its components from its Init.
///
/// Fixed capacity and no allocation: game.dll calls these methods on the
/// engine's instance, so nothing here may allocate in one DLL and free in another.
///
/// The registry **borrows** each ComponentInfo: its name, fields and function
/// pointers live in the DLL that declared the component. A DLL must
/// unregister its components before it is unloaded, which the engine does
/// with `UnregisterAllOwnedBy(ComponentOwner::Game)` on the game.dll reload path.
///
/// Iteration (Count() / At()) is in registration order, so the Inspector's
/// "Add Component" list and saved files are stable between runs.
///
/// Main thread only, like the scene.
class ComponentRegistry {
public:
    /// Maximum number of registered component types.
    static constexpr uint32_t kCapacity = 256;

    /// Registers a component type.
    /// @param info  Description to borrow; must outlive the registration.
    /// @param owner Which side registers it.
    /// @return RegisterResult::Ok, or why it was refused.
    RegisterResult Register(const ComponentInfo* info, ComponentOwner owner);

    /// Removes one component type.
    /// @param id The type.
    /// @return False if it wasn't registered.
    bool Unregister(ComponentTypeID id);

    /// Removes every component type registered by one owner.
    /// @param owner The owner, usually ComponentOwner::Game.
    /// @return Number of types removed.
    uint32_t UnregisterAllOwnedBy(ComponentOwner owner);

    /// Removes every component type.
    void Clear();

    /// Finds a component type by ID.
    /// @param id The type.
    /// @return Its description, or nullptr if not registered.
    [[nodiscard]] const ComponentInfo* Find(ComponentTypeID id) const;

    /// Finds a component type by registered name.
    /// @param name The name, e.g. "game.Health".
    /// @return Its description, or nullptr if not registered.
    [[nodiscard]] const ComponentInfo* Find(const char* name) const;

    /// @return Number of registered types.
    [[nodiscard]] uint32_t Count() const { return m_count; }

    /// Returns a registered type by position, in registration order.
    /// @param index Position in [0, Count()).
    /// @return Its description, or nullptr if out of range.
    [[nodiscard]] const ComponentInfo* At(uint32_t index) const;

    /// Returns who registered the type at a position.
    /// @param index Position in [0, Count()).
    /// @return Its owner.
    [[nodiscard]] ComponentOwner OwnerAt(uint32_t index) const;

    /// Returns whether a type is registered with a given owner.
    /// @param id    The type.
    /// @param owner The owner to check.
    /// @return True if @p id is registered by @p owner.
    [[nodiscard]] bool IsOwnedBy(ComponentTypeID id, ComponentOwner owner) const;

    /// Finds a component type by its C++ type.
    /// @tparam T Component type, declared with NOX_COMPONENT.
    /// @return Its description, or nullptr if not registered.
    template <typename T>
    [[nodiscard]] const ComponentInfo* Find() const { return Find(ComponentID<T>()); }

private:
    [[nodiscard]] int32_t IndexOf(ComponentTypeID id) const;

    struct Entry {
        const ComponentInfo* info  = nullptr;
        ComponentOwner       owner = ComponentOwner::Engine;
    };

    Entry    m_entries[kCapacity] = {};
    uint32_t m_count              = 0;
};

/// Outcome of RegisterAllComponents().
struct RegisterAllResult {
    uint32_t registered = 0; ///< Components registered.
    uint32_t failed     = 0; ///< Components refused (each one logged).
};

/// Builds and registers every component declared with NOX_COMPONENT in the calling DLL.
///
/// Inline on purpose: it reads the calling DLL's own local component list.
/// Failures are logged with the component name and reason; the remaining
/// components are still registered.
/// @param registry Registry to add them to (the engine's).
/// @param owner    Which side is registering.
/// @return How many were registered and how many failed.
inline RegisterAllResult RegisterAllComponents(ComponentRegistry& registry, const ComponentOwner owner) {
    RegisterAllResult result;
    const LocalComponentList& local = GetLocalComponentList();

    if (local.overflow) {
        Log::Error("Components: more than {} NOX_COMPONENT / NOX_META declarations in one module; the rest are missing",
                   LocalComponentList::kCapacity);
    }

    for (uint32_t i = 0; i < local.componentCount; ++i) {
        const LocalComponentList::ComponentEntry& entry = local.components[i];

        ValidationError error;
        const ComponentInfo* info = entry.build(error);
        if (info == nullptr) {
            Log::Error("Component '{}' not registered: {}", entry.name, error.message);
            ++result.failed;
            continue;
        }

        const RegisterResult registered = registry.Register(info, owner);
        if (registered != RegisterResult::Ok) {
            Log::Error("Component '{}' not registered: {}", entry.name, ToString(registered));
            ++result.failed;
            continue;
        }
        ++result.registered;
    }
    return result;
}