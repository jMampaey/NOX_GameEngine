#include "editor_commands.hpp"
#include "component_edit.hpp"

#include <cstring>
#include <memory>
#include <utility>

namespace {

// The info registered for `type` now, if its size is still `size` — after
// a hot reload that changed the layout, the old bytes don't fit any more
const ComponentInfo* CurrentInfo(IScene& scene, const ComponentTypeID type, const size_t size) {
    const ComponentRegistry* registry = scene.GetComponentRegistry();
    const ComponentInfo*     info     = registry ? registry->Find(type) : nullptr;
    return info && info->size == size ? info : nullptr;
}

} // namespace

namespace EditCommands {

std::string ShortComponentName(const char* registeredName) {
    if (!registeredName) return {};
    const char* dot = std::strchr(registeredName, '.');
    return dot ? std::string(dot + 1) : std::string(registeredName);
}

std::string EntityName(IScene& scene, const EntityID entity) {
    char name[64] = {};
    scene.GetEntityName(entity, name, sizeof(name));
    return name;
}

// ── SetComponent ───────────────────────────────────────────────────────────

SetComponent::SetComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                           std::vector<unsigned char> before, std::vector<unsigned char> after, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_before(std::move(before)),
      m_after(std::move(after)), m_label(std::move(label)) {}

bool SetComponent::Apply(const std::vector<unsigned char>& value) const {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, value.size());
    if (entity == INVALID_ENTITY || !info) return false;
    ValidationError error;
    return ComponentEdit::Commit(m_scene, entity, *info, value.data(), error);
}

size_t SetComponent::SizeBytes() const {
    return sizeof(*this) + m_before.size() + m_after.size() + m_typeName.size() + m_label.size();
}

bool SetComponent::MergeWith(const ICommand& next) {
    const auto* other = dynamic_cast<const SetComponent*>(&next);
    if (!other || &other->m_scene != &m_scene || other->m_entity != m_entity || other->m_type != m_type ||
        other->m_after.size() != m_after.size())
        return false;
    m_after = other->m_after;
    return true;
}

// ── AddComponent ───────────────────────────────────────────────────────────

AddComponent::AddComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_size(info.size),
      m_label(std::move(label)) {}

bool AddComponent::Execute() {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, m_size);
    if (entity == INVALID_ENTITY || !info || m_scene.HasComponent(entity, m_type)) return false;

    void* value = m_scene.AddComponent(entity, *info);
    if (!value) return false;
    // Redo: exactly what the component held when it was undone
    if (m_value.size() == m_size) std::memcpy(value, m_value.data(), m_size);
    return true;
}

bool AddComponent::Undo() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    const void* value = m_scene.GetComponentData(entity, m_type, m_size);
    if (!value) return false;
    m_value.assign(static_cast<const unsigned char*>(value), static_cast<const unsigned char*>(value) + m_size);
    return m_scene.RemoveComponent(entity, m_type);
}

size_t AddComponent::SizeBytes() const {
    return sizeof(*this) + m_size + m_typeName.size() + m_label.size();
}

// ── RemoveComponent ────────────────────────────────────────────────────────

RemoveComponent::RemoveComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                                 std::vector<unsigned char> value, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_value(std::move(value)),
      m_label(std::move(label)) {}

bool RemoveComponent::Execute() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    return entity != INVALID_ENTITY && m_scene.RemoveComponent(entity, m_type);
}

bool RemoveComponent::Undo() {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, m_value.size());
    if (entity == INVALID_ENTITY || !info || m_scene.HasComponent(entity, m_type)) return false;
    void* value = m_scene.AddComponent(entity, *info);
    if (!value) return false;
    std::memcpy(value, m_value.data(), m_value.size());
    return true;
}

size_t RemoveComponent::SizeBytes() const {
    return sizeof(*this) + m_value.size() + m_typeName.size() + m_label.size();
}

// ── RemoveUnresolved ───────────────────────────────────────────────────────

RemoveUnresolved::RemoveUnresolved(IScene& scene, const EntityUUID& entity, std::string name, std::string json,
                                   std::string label)
    : m_scene(scene), m_entity(entity), m_name(std::move(name)), m_json(std::move(json)),
      m_label(std::move(label)) {}

bool RemoveUnresolved::Execute() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    m_scene.SetUnresolvedComponent(entity, m_name.c_str(), nullptr);
    return true;
}

bool RemoveUnresolved::Undo() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    m_scene.SetUnresolvedComponent(entity, m_name.c_str(), m_json.c_str());
    return true;
}

size_t RemoveUnresolved::SizeBytes() const {
    return sizeof(*this) + m_name.size() + m_json.size() + m_label.size();
}

} // namespace EditCommands

// ── EditorCommands ─────────────────────────────────────────────────────────

bool EditorCommands::Run(std::unique_ptr<ICommand> command) {
    const bool ok = m_stack ? m_stack->Execute(std::move(command)) : command && command->Execute();
    if (ok && onChanged) onChanged();
    return ok;
}

std::vector<unsigned char> EditorCommands::CaptureComponent(const EntityID entity, const ComponentInfo& info) const {
    std::vector<unsigned char> bytes;
    if (!m_scene) return bytes;
    if (const void* value = m_scene->GetComponentData(entity, info.id, info.size))
        bytes.assign(static_cast<const unsigned char*>(value), static_cast<const unsigned char*>(value) + info.size);
    return bytes;
}

const ComponentInfo* EditorCommands::FindInfo(const char* name) const {
    const ComponentRegistry* registry = m_scene ? m_scene->GetComponentRegistry() : nullptr;
    return registry && name ? registry->Find(name) : nullptr;
}

bool EditorCommands::SetComponent(const EntityID entity, const ComponentInfo& info, const void* edited,
                                  ValidationError& error) {
    error = {};
    if (!m_scene || !edited) {
        error.Set("no scene");
        return false;
    }
    std::vector<unsigned char> before = CaptureComponent(entity, info);
    if (before.empty()) {
        error.Set("the entity no longer has this component");
        return false;
    }
    // Rejected values never become a step
    if (!ValidateComponent(info, edited, error)) return false;

    std::vector<unsigned char> after(static_cast<const unsigned char*>(edited),
                                     static_cast<const unsigned char*>(edited) + info.size);
    if (after == before) return true; // nothing to do

    std::string label = "Edit " + EditCommands::ShortComponentName(info.name) + " on \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    if (!Run(std::make_unique<EditCommands::SetComponent>(*m_scene, m_scene->GetEntityUUID(entity), info,
                                                          std::move(before), std::move(after), std::move(label)))) {
        error.Set("the value could not be applied");
        return false;
    }
    return true;
}

bool EditorCommands::RecordComponentEdit(const EntityID entity, const ComponentInfo& info,
                                         const std::vector<unsigned char>& before, const char* label) {
    if (!m_scene || before.size() != info.size) return false;
    std::vector<unsigned char> after = CaptureComponent(entity, info);
    if (after.empty() || after == before) return false;

    ValidationError error;
    if (!ValidateComponent(info, after.data(), error)) {
        ComponentEdit::Commit(*m_scene, entity, info, before.data(), error); // put the old value back
        return false;
    }

    std::string text = label ? std::string(label)
                             : "Edit " + EditCommands::ShortComponentName(info.name) + " on";
    text += " \"" + EditCommands::EntityName(*m_scene, entity) + "\"";
    // Execute writes `after`, which the scene already holds: harmless
    return Run(std::make_unique<EditCommands::SetComponent>(*m_scene, m_scene->GetEntityUUID(entity), info, before,
                                                            std::move(after), std::move(text)));
}

bool EditorCommands::AddComponent(const EntityID entity, const ComponentInfo& info) {
    if (!m_scene || m_scene->HasComponent(entity, info.id)) return false;
    std::string label = "Add " + EditCommands::ShortComponentName(info.name) + " to \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    return Run(std::make_unique<EditCommands::AddComponent>(*m_scene, m_scene->GetEntityUUID(entity), info,
                                                            std::move(label)));
}

bool EditorCommands::RemoveComponent(const EntityID entity, const ComponentTypeID type) {
    if (!m_scene) return false;
    const ComponentRegistry* registry = m_scene->GetComponentRegistry();
    const ComponentInfo*     info     = registry ? registry->Find(type) : nullptr;
    if (!info) return false;
    std::vector<unsigned char> value = CaptureComponent(entity, *info);
    if (value.empty()) return false;

    std::string label = "Remove " + EditCommands::ShortComponentName(info->name) + " from \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    return Run(std::make_unique<EditCommands::RemoveComponent>(*m_scene, m_scene->GetEntityUUID(entity), *info,
                                                               std::move(value), std::move(label)));
}

bool EditorCommands::RemoveUnresolvedComponent(const EntityID entity, const char* name) {
    if (!m_scene || !name) return false;
    const uint32_t count = m_scene->GetUnresolvedComponentCount(entity);
    for (uint32_t i = 0; i < count; ++i) {
        const char* entryName = nullptr;
        const char* json      = nullptr;
        if (!m_scene->GetUnresolvedComponent(entity, i, &entryName, &json) || std::strcmp(entryName, name) != 0)
            continue;
        std::string label = "Remove " + std::string(name) + " from \"" + EditCommands::EntityName(*m_scene, entity) +
                            "\"";
        return Run(std::make_unique<EditCommands::RemoveUnresolved>(*m_scene, m_scene->GetEntityUUID(entity),
                                                                    std::string(name), std::string(json),
                                                                    std::move(label)));
    }
    return false;
}

UndoStack::Result EditorCommands::Undo() {
    if (!m_stack) return {};
    UndoStack::Result result = m_stack->Undo();
    if (result.status != UndoStack::Status::Nothing && onChanged) onChanged();
    return result;
}

UndoStack::Result EditorCommands::Redo() {
    if (!m_stack) return {};
    UndoStack::Result result = m_stack->Redo();
    if (result.status != UndoStack::Status::Nothing && onChanged) onChanged();
    return result;
}