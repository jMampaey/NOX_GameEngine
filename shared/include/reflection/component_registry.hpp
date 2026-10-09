#pragma once

#include "reflection.hpp"
#include "log.hpp"

#include <cstdint>

// ── component_registry.hpp ─────────────────────────────────────────────────
//
// ComponentRegistry — every component type the running engine knows about,
// looked up by ComponentTypeID or by name (Phase 17, Step 1).
//
// One instance, owned by the engine. game.dll reaches it through
// GameContext (Step 2) and registers its components from GameModule::Init.
//
// Fixed capacity and no allocation: game.dll calls these methods on the
// engine's instance, so nothing here may allocate in one DLL and free in
// another.
//
// The registry BORROWS each ComponentInfo — its name, fields and function
// pointers live in the DLL that declared the component. A DLL must
// unregister its components before it is unloaded:
// UnregisterAllOwnedBy(ComponentOwner::Game) on the game.dll reload path.
//
// Iteration (Count / At) is in registration order, so the Inspector's
// "Add Component" list and saved files are stable between runs.
//
// Main thread only, like the scene.

enum class ComponentOwner : uint8_t {
    Engine,
    Game,
};

enum class RegisterResult : uint8_t {
    Ok,
    InvalidInfo,    // null, missing name/fields/construct, or id != HashComponentName(name)
    InvalidName,    // empty, or a character other than A-Z a-z 0-9 . _
    DuplicateName,  // a component with this name is already registered
    HashCollision,  // a different name already has this ComponentTypeID
    Full,
};

const char* ToString(RegisterResult result);

class ComponentRegistry {
public:
    static constexpr uint32_t kCapacity = 256;

    RegisterResult Register(const ComponentInfo* info, ComponentOwner owner);

    // Returns false if the id is not registered
    bool Unregister(ComponentTypeID id);

    // Returns the number of components removed
    uint32_t UnregisterAllOwnedBy(ComponentOwner owner);

    void Clear();

    [[nodiscard]] const ComponentInfo* Find(ComponentTypeID id) const;
    [[nodiscard]] const ComponentInfo* Find(const char* name) const;

    // Registration order
    [[nodiscard]] uint32_t Count() const { return m_count; }
    [[nodiscard]] const ComponentInfo* At(uint32_t index) const;
    [[nodiscard]] ComponentOwner OwnerAt(uint32_t index) const;

    // True if `id` is registered with this owner
    [[nodiscard]] bool IsOwnedBy(ComponentTypeID id, ComponentOwner owner) const;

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

struct RegisterAllResult {
    uint32_t registered = 0;
    uint32_t failed     = 0;
};

// Builds and registers every component declared with NOX_COMPONENT in THE
// CALLING DLL (inline on purpose: it reads that DLL's own local list).
// Failures are logged with the component name and reason; the remaining
// components are still registered.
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