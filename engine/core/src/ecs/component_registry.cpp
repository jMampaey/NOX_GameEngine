#include "component_registry.hpp"

#include <cstring>

namespace {

bool IsValidName(const char* name) {
    if (name == nullptr || name[0] == '\0') return false;
    for (const char* p = name; *p != '\0'; ++p) {
        const char c = *p;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_';
        if (!ok) return false;
    }
    return true;
}

} // namespace

const char* ToString(const RegisterResult result) {
    switch (result) {
        case RegisterResult::Ok:            return "ok";
        case RegisterResult::InvalidInfo:   return "invalid component description";
        case RegisterResult::InvalidName:   return "invalid name (use A-Z a-z 0-9 . _)";
        case RegisterResult::DuplicateName: return "a component with this name is already registered";
        case RegisterResult::HashCollision: return "name hash collides with another registered component";
        case RegisterResult::Full:          return "component registry is full";
    }
    return "unknown";
}

RegisterResult ComponentRegistry::Register(const ComponentInfo* info, const ComponentOwner owner) {
    if (info == nullptr || info->construct == nullptr || (info->fieldCount > 0 && info->fields == nullptr)) {
        return RegisterResult::InvalidInfo;
    }
    if (!IsValidName(info->name)) return RegisterResult::InvalidName;

    // Name first, then id: an exact re-registration reports DuplicateName,
    // a different name with the same id reports HashCollision
    if (Find(info->name) != nullptr) return RegisterResult::DuplicateName;
    if (IndexOf(info->id) >= 0) return RegisterResult::HashCollision;
    if (info->id != HashComponentName(info->name)) return RegisterResult::InvalidInfo;

    if (m_count >= kCapacity) return RegisterResult::Full;

    m_entries[m_count++] = {info, owner};
    return RegisterResult::Ok;
}

bool ComponentRegistry::Unregister(const ComponentTypeID id) {
    const int32_t index = IndexOf(id);
    if (index < 0) return false;

    // Shift down to keep registration order
    for (uint32_t i = static_cast<uint32_t>(index); i + 1 < m_count; ++i) m_entries[i] = m_entries[i + 1];
    m_entries[--m_count] = {};
    return true;
}

uint32_t ComponentRegistry::UnregisterAllOwnedBy(const ComponentOwner owner) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < m_count; ++i) {
        if (m_entries[i].owner != owner) m_entries[kept++] = m_entries[i];
    }
    const uint32_t removed = m_count - kept;
    for (uint32_t i = kept; i < m_count; ++i) m_entries[i] = {};
    m_count = kept;
    return removed;
}

void ComponentRegistry::Clear() {
    for (uint32_t i = 0; i < m_count; ++i) m_entries[i] = {};
    m_count = 0;
}

const ComponentInfo* ComponentRegistry::Find(const ComponentTypeID id) const {
    const int32_t index = IndexOf(id);
    return index >= 0 ? m_entries[index].info : nullptr;
}

const ComponentInfo* ComponentRegistry::Find(const char* name) const {
    if (name == nullptr) return nullptr;
    for (uint32_t i = 0; i < m_count; ++i) {
        if (std::strcmp(m_entries[i].info->name, name) == 0) return m_entries[i].info;
    }
    return nullptr;
}

const ComponentInfo* ComponentRegistry::At(const uint32_t index) const {
    return index < m_count ? m_entries[index].info : nullptr;
}

ComponentOwner ComponentRegistry::OwnerAt(const uint32_t index) const {
    return index < m_count ? m_entries[index].owner : ComponentOwner::Engine;
}

bool ComponentRegistry::IsOwnedBy(const ComponentTypeID id, const ComponentOwner owner) const {
    const int32_t index = IndexOf(id);
    return index >= 0 && m_entries[index].owner == owner;
}

int32_t ComponentRegistry::IndexOf(const ComponentTypeID id) const {
    if (id == INVALID_COMPONENT_TYPE) return -1;
    for (uint32_t i = 0; i < m_count; ++i) {
        if (m_entries[i].info->id == id) return static_cast<int32_t>(i);
    }
    return -1;
}